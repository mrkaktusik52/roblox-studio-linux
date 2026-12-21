use crate::{scene, storage, values};
use anyhow::{Context, Result, bail, ensure};
use rbx_dom_weak::{
    InstanceBuilder, WeakDom,
    types::{Ref, Variant},
    ustr,
};
use serde_json::{Value, json};
use std::collections::HashSet;

pub const MUTATIONS: &[&str] = &[
    "create",
    "set",
    "write_script",
    "duplicate",
    "reparent",
    "delete",
    "group",
    "ungroup",
];

fn parent(dom: &WeakDom, args: &Value) -> Result<Ref> {
    if let Some(q) = args.get("parent") {
        scene::resolve(dom, q.as_str().context("expected parent id or path")?)
    } else {
        Ok(dom
            .root()
            .children()
            .iter()
            .find(|&&id| dom.get_by_ref(id).unwrap().class == "Workspace")
            .copied()
            .unwrap_or(dom.root_ref()))
    }
}

fn protected(dom: &WeakDom, id: Ref) -> bool {
    let n = dom.get_by_ref(id).unwrap();
    values::is_service(n.class.as_str())
        || matches!(
            n.class.as_str(),
            "Terrain" | "StarterPlayerScripts" | "StarterCharacterScripts"
        )
}

fn create(dom: &mut WeakDom, args: &Value) -> Result<Ref> {
    let class = args["class"].as_str().context("class is required")?;
    let target = parent(dom, args)?;
    if values::is_service(class) {
        ensure!(
            target == dom.root_ref()
                && dom
                    .root()
                    .children()
                    .iter()
                    .all(|&id| dom.get_by_ref(id).unwrap().class != class),
            "a service must be unique and parented to game"
        );
    } else {
        ensure!(
            values::creatable(class),
            "unknown or non-creatable class '{class}'"
        );
    }
    let id = dom.insert(target, InstanceBuilder::new(class));
    let defaults = if values::is_a(class, "BasePart") {
        json!({"Anchored":true,"Position":[0,3,0],"Size":[4,1,2],"Color":"#a3a2a5"})
    } else if values::is_a(class, "GuiObject") {
        let mut defaults =
            json!({"Position":[0,24,0,24],"Size":[0,200,0,60],"BackgroundColor3":"#edf2f7"});
        if matches!(class, "TextLabel" | "TextButton" | "TextBox") {
            defaults["Text"] = json!(class);
            defaults["TextSize"] = json!(18);
        }
        defaults
    } else {
        match class {
            "Script" | "LocalScript" => json!({"Source":"print(\"Hello, world!\")\n"}),
            "ModuleScript" => json!({"Source":"local module = {}\n\nreturn module\n"}),
            _ => json!({}),
        }
    };
    values::set(dom, id, defaults.as_object().unwrap())?;
    if let Some(name) = args.get("name") {
        values::set(dom, id, json!({"Name":name}).as_object().unwrap())?;
    }
    if let Some(props) = args.get("properties") {
        values::set(
            dom,
            id,
            props.as_object().context("properties must be an object")?,
        )?;
    }
    Ok(id)
}

fn remove(dom: &mut WeakDom, ids: &[Ref]) {
    let mut deleted = HashSet::new();
    for &id in ids {
        deleted.extend(dom.descendants_of(id).map(|i| i.referent()));
        dom.destroy(id);
    }
    let updates: Vec<_> = dom
        .descendants()
        .flat_map(|n| {
            n.properties.iter().filter_map(|(k, v)| {
                if let Variant::Ref(id) = v
                    && deleted.contains(id)
                {
                    Some((n.referent(), *k))
                } else {
                    None
                }
            })
        })
        .collect();
    for (id, key) in updates {
        dom.get_by_ref_mut(id)
            .unwrap()
            .properties
            .insert(key, Variant::Ref(Ref::none()));
    }
}

pub fn apply(dom: &mut WeakDom, selection: &mut Vec<Ref>, args: &Value) -> Result<Value> {
    let op = args["op"].as_str().context("operation is required")?;
    if op == "create" {
        let id = create(dom, args)?;
        *selection = vec![id];
        return Ok(json!({"id":id}));
    }
    if op == "import_model" {
        let target = parent(dom, args)?;
        let path = args["path"].as_str().context("missing model path")?;
        ensure!(
            storage::format(path.as_ref())?.1,
            "insert a model (.rbxm or .rbxmx)"
        );
        let (src, binding) = storage::Binding::open(path.as_ref())?;
        ensure!(
            binding.warnings.is_empty(),
            "import warnings: {}",
            binding.warnings.join("\n")
        );
        let ids = src.clone_multiple_into_external(src.root().children(), dom);
        for id in &ids {
            dom.transfer_within(*id, target);
        }
        *selection = ids.clone();
        return Ok(json!({"ids":ids}));
    }
    let ids = scene::ids(dom, args)?;
    ensure!(!ids.is_empty(), "select an instance");
    let roots = scene::roots(dom, &ids);
    if !matches!(op, "set" | "write_script") {
        ensure!(
            roots.iter().all(|&id| !protected(dom, id)),
            "cannot move, clone or delete a protected instance"
        );
    }
    match op {
        "set" => {
            let props = args["properties"]
                .as_object()
                .context("properties must be an object")?;
            ensure!(!props.is_empty(), "provide at least one property");
            for &id in &ids {
                values::set(dom, id, props)?;
            }
        }
        "write_script" => {
            ensure!(ids.len() == 1, "write one script at a time");
            let id = ids[0];
            let current = scene::script_source(dom.get_by_ref(id).unwrap())?;
            if let Some(before) = args.get("expected_source") {
                ensure!(before == current, "source changed. Read the script again");
            }
            values::set(
                dom,
                id,
                json!({"Source":args["source"]}).as_object().unwrap(),
            )?;
        }
        "delete" => {
            remove(dom, &roots);
            selection.retain(|id| dom.get_by_ref(*id).is_some());
        }
        "reparent" => {
            ensure!(args.get("parent").is_some(), "parent is required");
            let target = parent(dom, args)?;
            ensure!(
                !dom.ancestors_of(target)
                    .any(|p| roots.contains(&p.referent())),
                "circular parenting is forbidden"
            );
            for &id in &roots {
                dom.transfer_within(id, target);
            }
            *selection = roots;
        }
        "duplicate" => {
            // A single remap for the entire forest preserves references across siblings.
            let mut cloned = Vec::new();
            let mut mapping = std::collections::HashMap::new();
            for id in roots {
                let target = if args.get("parent").is_some() {
                    parent(dom, args)?
                } else {
                    dom.get_by_ref(id).unwrap().parent()
                };
                ensure!(
                    !dom.ancestors_of(target).any(|p| p.referent() == id),
                    "cannot duplicate into itself"
                );
                let copy = dom.clone_within(id);
                mapping.extend(
                    dom.descendants_of(id)
                        .zip(dom.descendants_of(copy))
                        .map(|(a, b)| (a.referent(), b.referent())),
                );
                dom.transfer_within(copy, target);
                cloned.push(copy);
            }
            for &id in mapping.values() {
                let inst = dom.get_by_ref_mut(id).unwrap();
                for v in inst.properties.values_mut() {
                    if let Variant::Ref(old) = v
                        && let Some(new) = mapping.get(old)
                    {
                        *old = *new;
                    }
                }
            }
            *selection = cloned.clone();
            return Ok(json!({"ids":cloned}));
        }
        "group" => {
            let target = dom.get_by_ref(roots[0]).unwrap().parent();
            let name = if let Some(name) = args.get("name") {
                values::validate_text(name)?
            } else {
                "Model"
            };
            let model = dom.insert(target, InstanceBuilder::new("Model").with_name(name));
            for id in roots {
                dom.transfer_within(id, model);
            }
            *selection = vec![model];
            return Ok(json!({"id":model}));
        }
        "ungroup" => {
            selection.clear();
            for &id in &roots {
                let i = dom.get_by_ref(id).unwrap();
                ensure!(
                    matches!(i.class.as_str(), "Model" | "Folder"),
                    "select a model or folder"
                );
                let target = i.parent();
                for child in i.children().to_vec() {
                    dom.transfer_within(child, target);
                    selection.push(child);
                }
            }
            remove(dom, &roots);
        }
        _ => bail!("unknown edit {op}"),
    }
    Ok(json!({"ids":ids}))
}

// A batch may address earlier results by "$name" without relying on unique
// display names. Only explicit ID fields are substituted, never script text.
pub fn batch(dom: &mut WeakDom, selection: &mut Vec<Ref>, ops: &[Value]) -> Result<Value> {
    let mut aliases = std::collections::HashMap::new();
    let mut results = Vec::new();
    for (index, op) in ops.iter().enumerate() {
        let mut args = op.clone();
        ensure!(
            MUTATIONS.contains(&op["op"].as_str().unwrap_or("")),
            "unsupported operation at index {index}"
        );
        for key in ["id", "parent"] {
            if let Some(s) = args[key].as_str().and_then(|s| s.strip_prefix('$')) {
                let r: &Value = aliases.get(s).context("unknown alias")?;
                args[key] = r.clone();
            }
        }
        let result =
            apply(dom, selection, &args).with_context(|| format!("operation {}", index + 1))?;
        if let Some(alias) = op.get("as") {
            let name = alias.as_str().context("expected alias string")?;
            ensure!(
                !name.is_empty() && result["id"].is_string() && !aliases.contains_key(name),
                "alias must be unique and refer to a created instance"
            );
            aliases.insert(name.to_owned(), result["id"].clone());
        }
        results.push(result);
    }
    Ok(json!({"results":results,"aliases":aliases}))
}

pub fn script_search(dom: &WeakDom, args: &Value) -> Result<Value> {
    let needle = args["query"].as_str().context("missing query")?;
    ensure!(!needle.is_empty(), "enter text to search for");
    let mut matches = Vec::new();
    for n in dom.descendants() {
        if let Some(Variant::String(s)) = n.properties.get(&ustr("Source")) {
            for (index, line) in s.lines().enumerate() {
                if line.contains(needle) {
                    matches.push(json!({"id":n.referent(),"path":dom.full_path_of(n.referent(),"."),"line":index+1,"text":line.chars().take(400).collect::<String>()}));
                    if matches.len() >= 200 {
                        return Ok(json!({"matches":matches,"truncated":true}));
                    }
                }
            }
        }
    }
    Ok(json!({"matches":matches,"truncated":false}))
}
