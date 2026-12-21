use crate::values::{self, bool_prop, cf, components, get, is_a, number, prop_json, size};
use anyhow::{Context, Result, ensure};
use rbx_dom_weak::{
    Instance, InstanceBuilder, WeakDom,
    types::{Ref, Variant},
};
use serde_json::{Value, json};

pub fn new(template: &str) -> Result<WeakDom> {
    ensure!(
        matches!(template, "empty" | "baseplate" | "model"),
        "unknown template"
    );
    let mut dom = WeakDom::new(InstanceBuilder::new("DataModel"));
    if template == "model" {
        return Ok(dom);
    }
    let ws = dom.insert(dom.root_ref(), InstanceBuilder::new("Workspace"));
    for c in [
        "Players",
        "Lighting",
        "MaterialService",
        "ReplicatedFirst",
        "ReplicatedStorage",
        "ServerScriptService",
        "ServerStorage",
        "StarterGui",
        "StarterPack",
        "StarterPlayer",
        "Teams",
        "SoundService",
        "TextChatService",
    ] {
        let service = dom.insert(dom.root_ref(), InstanceBuilder::new(c));
        if c == "StarterPlayer" {
            for sub in ["StarterPlayerScripts", "StarterCharacterScripts"] {
                dom.insert(service, InstanceBuilder::new(sub));
            }
        }
    }
    if template == "baseplate" {
        for (c, n, props) in [
            (
                "Part",
                "Baseplate",
                json!({"Position":[0,-4,0],"Size":[512,8,512],"Color":"#939ba2","Material":"Concrete","Anchored":true,"Locked":true}),
            ),
            (
                "SpawnLocation",
                "SpawnLocation",
                json!({"Position":[0,0.5,0],"Size":[12,1,12],"Color":"#e6ebed","Material":"SmoothPlastic","Anchored":true,"Neutral":true}),
            ),
        ] {
            let id = dom.insert(ws, InstanceBuilder::new(c).with_name(n));
            values::set(&mut dom, id, props.as_object().unwrap())?;
        }
    }
    Ok(dom)
}

pub fn resolve(dom: &WeakDom, query: &str) -> Result<Ref> {
    if query == "game" || query == "/" {
        return Ok(dom.root_ref());
    }
    if query.len() == 32
        && let Ok(id) = query.parse()
        && dom.get_by_ref(id).is_some()
    {
        return Ok(id);
    }
    let mut parent = dom.root();
    for step in query
        .strip_prefix("game.")
        .unwrap_or(query)
        .trim_start_matches('/')
        .split(['.', '/'])
    {
        ensure!(!step.is_empty(), "empty instance path component");
        let mut matches = parent
            .children()
            .iter()
            .filter_map(|&id| dom.get_by_ref(id))
            .filter(|n| n.name == step);
        parent = matches
            .next()
            .with_context(|| format!("instance '{query}' not found"))?;
        ensure!(
            matches.next().is_none(),
            "ambiguous path '{query}', specify the instance id"
        );
    }
    Ok(parent.referent())
}

pub fn id(dom: &WeakDom, value: &Value) -> Result<Ref> {
    let id = resolve(
        dom,
        value.as_str().context("expected an instance id or path")?,
    )?;
    ensure!(id != dom.root_ref(), "cannot edit DataModel root");
    Ok(id)
}

pub fn ids(dom: &WeakDom, args: &Value) -> Result<Vec<Ref>> {
    if let Some(list) = args.get("ids") {
        let entries = list.as_array().context("ids must be an array")?;
        ensure!(entries.len() <= 10_000, "too many ids");
        let mut seen = std::collections::HashSet::new();
        let mut result = Vec::new();
        for v in entries {
            let key = id(dom, v)?;
            if seen.insert(key) {
                result.push(key);
            }
        }
        Ok(result)
    } else {
        Ok(vec![id(dom, &args["id"])?])
    }
}

pub fn roots(dom: &WeakDom, ids: &[Ref]) -> Vec<Ref> {
    let selected: std::collections::HashSet<_> = ids.iter().copied().collect();
    ids.iter()
        .copied()
        .filter(|&id| {
            !dom.ancestors_of(id)
                .skip(1)
                .any(|p| selected.contains(&p.referent()))
        })
        .collect()
}

pub fn part_shape(inst: &Instance) -> &'static str {
    match inst.class.as_str() {
        "WedgePart" => "Wedge",
        "CornerWedgePart" => "CornerWedge",
        "TrussPart" => "Truss",
        "MeshPart" => "Mesh",
        _ => match get(inst, "Shape") {
            Some(Variant::EnumItem(v)) => values::enum_name(&v.ty, v.value).unwrap_or("Block"),
            Some(Variant::Enum(e)) => values::enum_name("PartType", e.to_u32()).unwrap_or("Block"),
            _ => "Block",
        },
    }
}

pub fn part(inst: &Instance) -> Value {
    let mut data = json!({
        "cf":components(cf(inst)), "size":values::array(size(inst)),
        "color":prop_json(inst,"Color"), "shape":part_shape(inst),
        "material":prop_json(inst,"Material"),
        "anchored":bool_prop(inst,"Anchored",false),"locked":bool_prop(inst,"Locked",false),
        "collide":bool_prop(inst,"CanCollide",true),"shadow":bool_prop(inst,"CastShadow",true),
        "transparency":number(inst,"Transparency",0.), "reflectance":number(inst,"Reflectance",0.)
    });
    if inst.class == "MeshPart" {
        data["mesh"] = prop_json(inst, "MeshContent")
            .or_else(|| prop_json(inst, "MeshId"))
            .unwrap_or_default();
    }
    data
}

pub fn summary(inst: &Instance) -> Value {
    json!({"id":inst.referent(),"parent":inst.parent(),"name":inst.name,"class":inst.class.as_str(),"children":inst.children().len()})
}

pub fn node(inst: &Instance) -> Value {
    let mut row = summary(inst);
    let class = inst.class.as_str();
    if is_a(class, "BasePart") {
        row["part"] = part(inst);
    } else if is_a(class, "GuiObject")
        || is_a(class, "LayerCollector")
        || matches!(class, "UICorner" | "UIStroke")
    {
        let mut ui = serde_json::Map::new();
        for key in [
            "Size",
            "Position",
            "AnchorPoint",
            "Visible",
            "Enabled",
            "DisplayOrder",
            "ZIndex",
            "BackgroundColor3",
            "BackgroundTransparency",
            "Text",
            "TextColor3",
            "TextSize",
            "TextScaled",
            "TextTransparency",
            "TextXAlignment",
            "TextYAlignment",
            "BorderSizePixel",
            "BorderColor3",
            "Image",
            "Rotation",
            "CornerRadius",
            "Thickness",
            "Color",
            "ClipsDescendants",
        ] {
            if let Some(v) = prop_json(inst, key) {
                ui.insert(key.to_string(), v);
            }
        }
        row["ui"] = ui.into();
    } else if is_a(class, "LuaSourceContainer") {
        row["disabled"] = json!(bool_prop(inst, "Disabled", false));
    } else if class == "Lighting" || is_a(class, "Light") {
        let mut light = serde_json::Map::new();
        for key in [
            "Brightness",
            "Ambient",
            "OutdoorAmbient",
            "TimeOfDay",
            "Color",
            "Enabled",
            "Range",
            "Shadows",
            "GlobalShadows",
            "FogColor",
            "FogEnd",
            "FogStart",
        ] {
            if let Some(v) = prop_json(inst, key) {
                light.insert(key.to_owned(), v);
            }
        }
        row["light"] = light.into();
    }
    row
}

pub fn nodes(dom: &WeakDom, root: Ref) -> Vec<Value> {
    dom.descendants_of(root).skip(1).map(node).collect()
}

pub fn list(dom: &WeakDom, args: &Value) -> Result<Value> {
    let root = resolve(dom, args["parent"].as_str().unwrap_or("game"))?;
    let text = args["query"].as_str().unwrap_or_default().to_lowercase();
    let class = args["class"].as_str();
    let recursive = args["recursive"].as_bool().unwrap_or(true);
    let limit = args["limit"].as_u64().unwrap_or(100).clamp(1, 1000) as usize;
    let offset = args["offset"].as_u64().unwrap_or(0) as usize;
    let mut items = Vec::new();
    let mut count = 0;
    for inst in dom.descendants_of(root).skip(1) {
        if !recursive && inst.parent() != root {
            break;
        }
        if class.is_some_and(|c| !is_a(inst.class.as_str(), c))
            || !inst.name.to_lowercase().contains(&text)
        {
            continue;
        }
        if count >= offset && items.len() < limit {
            let mut item = summary(inst);
            item["path"] = json!(dom.full_path_of(inst.referent(), "."));
            items.push(item);
        }
        count += 1;
    }
    Ok(json!({"items":items,"total":count,"offset":offset,"root":root}))
}

pub fn script_source(inst: &Instance) -> Result<&str> {
    ensure!(
        is_a(inst.class.as_str(), "LuaSourceContainer"),
        "not a script"
    );
    match get(inst, "Source") {
        Some(Variant::String(s)) => Ok(s.as_str()),
        _ => Ok(""),
    }
}
