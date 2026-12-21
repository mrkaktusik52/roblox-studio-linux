pub mod edit;
pub mod history;
pub mod mcp;
pub mod physics;
pub mod scene;
pub mod simulation;
pub mod storage;
pub mod values;

use anyhow::{Context, Result, bail, ensure};
use history::History;
use rbx_dom_weak::{WeakDom, types::Ref};
use serde_json::{Value, json};
use std::path::Path;
use storage::Binding;

pub struct Editor {
    pub dom: WeakDom,
    pub selected: Vec<Ref>,
    binding: Binding,
    history: History,
    saved: u64,
    revision: u64,
}

impl Editor {
    pub fn new(template: &str) -> Result<Self> {
        Ok(Self::from_parts(scene::new(template)?, Binding::default()))
    }

    fn from_parts(dom: WeakDom, binding: Binding) -> Self {
        Self {
            dom,
            selected: vec![],
            binding,
            history: History::default(),
            saved: 0,
            revision: 0,
        }
    }

    pub fn open(path: &Path) -> Result<Self> {
        let (dom, binding) = Binding::open(path)?;
        Ok(Self::from_parts(dom, binding))
    }

    pub fn dirty(&self) -> bool {
        self.saved != self.history.current
    }

    pub fn status(&self) -> Value {
        json!({"revision":self.revision,"dirty":self.dirty(),"path":self.binding.path,
            "root":self.dom.root_ref(),"selection":self.selected,"warnings":self.binding.warnings,
            "undo":self.history.can_undo(),"redo":self.history.can_redo()})
    }

    pub fn request(&mut self, args: &Value) -> Result<Value> {
        let op = args["op"].as_str().context("missing op")?;
        if let Some(expected) = args.get("expected_revision") {
            ensure!(
                expected.as_u64() == Some(self.revision),
                "document changed. Refresh the scene before editing"
            );
        }
        let mut result = match op {
            "new" | "open" => {
                let mut next = if op == "open" {
                    Self::open(Path::new(args["path"].as_str().context("expected path")?))?
                } else {
                    Self::new(args["template"].as_str().unwrap_or("baseplate"))?
                };
                next.revision = self.revision + 1;
                *self = next;
                json!({})
            }
            "status" => json!({}),
            "validate_tool" => {
                json!({"command":mcp::command(&args["params"],true,args["read_only"].as_bool().unwrap_or(true))?})
            }
            "resolve" => json!({"id":scene::id(&self.dom,&args["id"])?}),
            "snapshot" => json!({"nodes":scene::nodes(&self.dom,self.dom.root_ref())}),
            "classes" => values::classes(),
            "check_script" => simulation::check(if let Some(src) = args["source"].as_str() {
                src
            } else {
                scene::script_source(
                    self.dom
                        .get_by_ref(scene::id(&self.dom, &args["id"])?)
                        .unwrap(),
                )?
            }),
            "playtest" => simulation::playtest(&self.dom, args)?,
            "list" => scene::list(&self.dom, args)?,
            "inspect" | "read_script" => {
                let id = scene::id(&self.dom, &args["id"])?;
                let n = self.dom.get_by_ref(id).unwrap();
                if op == "inspect" {
                    values::inspect(n)
                } else {
                    json!({"id":id,"name":n.name,"source":scene::script_source(n)?})
                }
            }
            "search_scripts" => edit::script_search(&self.dom, args)?,
            "select" => {
                self.selected = scene::ids(&self.dom, args)?;
                json!({})
            }
            "undo" | "redo" => {
                self.history
                    .navigate(&mut self.dom, &mut self.selected, op == "redo")?;
                self.revision += 1;
                json!({})
            }
            "save" => {
                let saved = self.binding.save(
                    &self.dom,
                    args["path"].as_str(),
                    args["overwrite"].as_bool().unwrap_or(false),
                    !self.dirty(),
                )?;
                self.saved = self.history.current;
                saved
            }
            "export_model" | "copy_file" => {
                let path = Path::new(args["path"].as_str().context("path required")?);
                let (xml, model) = storage::format(path)?;
                let roots = if op == "export_model" {
                    ensure!(model, "use .rbxm or .rbxmx for a selection");
                    scene::roots(&self.dom, &scene::ids(&self.dom, args)?)
                } else {
                    self.dom.root().children().to_vec()
                };
                ensure!(!roots.is_empty(), "nothing to export");
                let data = storage::verified_bytes(&self.dom, &roots, xml)?;
                let backup = storage::write_atomic(
                    path,
                    &data,
                    args["overwrite"].as_bool().unwrap_or(false),
                )?;
                json!({"bytes":data.len(),"backup":backup})
            }
            "batch" => {
                let ops = args["operations"]
                    .as_array()
                    .context("expected operations")?;
                let r = self.history.edit(
                    &mut self.dom,
                    &mut self.selected,
                    ops,
                    |dom, selection| edit::batch(dom, selection, ops),
                )?;
                self.revision += 1;
                r
            }
            op if edit::MUTATIONS.contains(&op) || op == "import_model" => {
                let r = self.history.edit(
                    &mut self.dom,
                    &mut self.selected,
                    std::slice::from_ref(args),
                    |dom, s| edit::apply(dom, s, args),
                )?;
                self.revision += 1;
                r
            }
            _ => bail!("unknown operation: {op}"),
        };
        result["status"] = self.status();
        Ok(result)
    }
}

pub fn reply(editor: &mut Editor, request: &Value) -> Value {
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| editor.request(request))) {
        Ok(Ok(reply)) => reply,
        Ok(Err(err)) => json!({"error":format!("{err:#}")}),
        Err(_) => json!({"error":"unsupported or malformed data"}),
    }
}
