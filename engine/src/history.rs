//! Property edits keep only touched instances. Structural edits keep a stable
//! referent snapshot so that selections, script tabs and cross-links survive undo.
use crate::scene;
use anyhow::{Context, Result, ensure};
use rbx_dom_weak::{
    Instance, InstanceBuilder, UstrMap, WeakDom,
    types::{Ref, Variant},
};
use serde_json::Value;
use std::collections::{HashSet, VecDeque};

pub fn copy_tree(dom: &WeakDom) -> WeakDom {
    fn builder(n: &Instance) -> InstanceBuilder {
        InstanceBuilder::new(n.class)
            .with_referent(n.referent())
            .with_name(n.name.clone())
            .with_properties(n.properties.clone())
    }
    let mut copy = WeakDom::new(builder(dom.root()));
    for n in dom.descendants().skip(1) {
        copy.insert(n.parent(), builder(n));
    }
    copy
}

struct Fields {
    id: Ref,
    name: String,
    props: UstrMap<Variant>,
}

enum Before {
    Tree(WeakDom),
    Properties(Vec<Fields>),
}

impl Before {
    fn capture(dom: &WeakDom, ops: &[Value]) -> Result<Self> {
        if ops
            .iter()
            .any(|a| a["op"] != "set" && a["op"] != "write_script")
        {
            return Ok(Self::Tree(copy_tree(dom)));
        }
        let mut seen = HashSet::new();
        let mut fields = Vec::new();
        for args in ops {
            for id in scene::ids(dom, args)? {
                if seen.insert(id) {
                    let i = dom.get_by_ref(id).unwrap();
                    fields.push(Fields {
                        id,
                        name: i.name.clone(),
                        props: i.properties.clone(),
                    });
                }
            }
        }
        Ok(Self::Properties(fields))
    }

    fn swap(&mut self, dom: &mut WeakDom) {
        match self {
            Self::Tree(old) => std::mem::swap(old, dom),
            Self::Properties(values) => {
                for f in values {
                    let item = dom
                        .get_by_ref_mut(f.id)
                        .expect("undo targets must exist in the same revision");
                    std::mem::swap(&mut f.name, &mut item.name);
                    std::mem::swap(&mut f.props, &mut item.properties);
                }
            }
        }
    }

    fn weight(&self) -> usize {
        fn size(props: &UstrMap<Variant>) -> usize {
            160 + props
                .values()
                .map(|p| {
                    96 + match p {
                        Variant::String(s) => s.len(),
                        Variant::BinaryString(s) => AsRef::<[u8]>::as_ref(s).len(),
                        _ => 0,
                    }
                })
                .sum::<usize>()
        }
        match self {
            Self::Tree(t) => t.descendants().map(|n| size(&n.properties)).sum(),
            Self::Properties(v) => v.iter().map(|f| size(&f.props)).sum(),
        }
    }
}

struct Entry {
    before: Before,
    selected: Vec<Ref>,
    state: u64,
    weight: usize,
}

#[derive(Default)]
pub struct History {
    undo: VecDeque<Entry>,
    redo: Vec<Entry>,
    next: u64,
    pub current: u64,
}

impl History {
    pub fn can_undo(&self) -> bool {
        !self.undo.is_empty()
    }
    pub fn can_redo(&self) -> bool {
        !self.redo.is_empty()
    }

    pub fn edit<T>(
        &mut self,
        dom: &mut WeakDom,
        selection: &mut Vec<Ref>,
        ops: &[Value],
        apply: impl FnOnce(&mut WeakDom, &mut Vec<Ref>) -> Result<T>,
    ) -> Result<T> {
        ensure!(
            !ops.is_empty() && ops.len() <= 5000,
            "expected 1 to 5000 operations"
        );
        // Resolve paths up front when tracking fields. A rename within a batch
        // must never redirect subsequent operations to an untracked instance.
        let mut before =
            if ops.len() > 1 && ops.iter().any(|op| op["properties"].get("Name").is_some()) {
                Before::Tree(copy_tree(dom))
            } else {
                Before::capture(dom, ops)?
            };
        let selected = selection.clone();
        let result =
            std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| apply(dom, selection)))
                .unwrap_or_else(|_| {
                    anyhow::Result::Err(anyhow::anyhow!("could not apply this edit"))
                });
        match result {
            Err(e) => {
                before.swap(dom);
                *selection = selected;
                Err(e)
            }
            Ok(result) => {
                let weight = before.weight();
                self.undo.push_back(Entry {
                    before,
                    selected,
                    state: self.current,
                    weight,
                });
                let mut total = self.undo.iter().map(|e| e.weight).sum::<usize>();
                while self.undo.len() > 1 && (self.undo.len() > 150 || total > 192 * 1024 * 1024) {
                    total -= self.undo.pop_front().unwrap().weight;
                }
                self.redo.clear();
                self.next += 1;
                self.current = self.next;
                Ok(result)
            }
        }
    }

    pub fn navigate(
        &mut self,
        dom: &mut WeakDom,
        selected: &mut Vec<Ref>,
        redo: bool,
    ) -> Result<()> {
        let mut entry = if redo {
            self.redo.pop()
        } else {
            self.undo.pop_back()
        }
        .context("no more history")?;
        entry.before.swap(dom);
        std::mem::swap(selected, &mut entry.selected);
        std::mem::swap(&mut self.current, &mut entry.state);
        if redo {
            self.undo.push_back(entry)
        } else {
            self.redo.push(entry)
        }
        Ok(())
    }
}
