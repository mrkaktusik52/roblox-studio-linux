//! Public tool catalog and capability boundary. Both transports use this
//! translation. No tool accepts an arbitrary filename or editor operation.
use anyhow::{Context, Result, bail, ensure};
use serde_json::{Value, json};

struct Tool {
    name: &'static str,
    op: &'static str,
    description: &'static str,
    schema: Value,
    read_only: bool,
    live: bool,
}

fn catalog() -> Vec<Tool> {
    let id = json!({"type":"string","description":"Instance ID returned by list_instances, or a unique path such as Workspace.Baseplate"});
    let ids = json!({"type":"array","items":id,"maxItems":10000});
    let props = json!({"type":"object","description":"Roblox properties by name. Vectors are numeric arrays, colors are #rrggbb, enum values are names. Orientation is degrees and Size is in studs. CFrame is XYZ and 9 row-major rotation components."});
    let text = json!({"type":"string"});
    let mut list = Vec::new();
    let mut add = |name,
                   op,
                   description,
                   mut fields: Value,
                   required: &[&str],
                   read_only: bool,
                   live: bool| {
        if !read_only {
            fields["expected_revision"] = json!({"type":"integer","minimum":0,"description":"Reject the edit if the document revision has changed."});
        }
        let schema = json!({"type":"object","additionalProperties":false,"properties":fields,"required":required});
        list.push(Tool {
            name,
            op,
            description,
            schema,
            read_only,
            live,
        });
    };
    add(
        "get_project",
        "status",
        "Get the active document, revision, selection, warnings and undo state.",
        json!({}),
        &[],
        true,
        false,
    );
    add(
        "list_instances",
        "list",
        "Explore the instance tree. Filter by name and inherited class. Page with limit and offset. Omit parent to list services and their descendants.",
        json!({
            "parent":id,"query":text,"class":text,"recursive":{"type":"boolean"},"limit":{"type":"integer","minimum":1,"maximum":1000},"offset":{"type":"integer","minimum":0}
        }),
        &[],
        true,
        false,
    );
    add(
        "get_instance",
        "inspect",
        "Get an instance's name, class, editable values, types and enum choices.",
        json!({"id":id}),
        &["id"],
        true,
        false,
    );
    add(
        "list_classes",
        "classes",
        "List all creatable Roblox classes in the bundled database.",
        json!({}),
        &[],
        true,
        false,
    );
    add(
        "read_script",
        "read_script",
        "Read a Script, LocalScript or ModuleScript by ID or path.",
        json!({"id":id}),
        &["id"],
        true,
        false,
    );
    add(
        "check_script",
        "check_script",
        "Compile Luau without running it. Supply the id of a script or text in source.",
        json!({"id":id,"source":text}),
        &[],
        true,
        false,
    );
    add(
        "run_playtest",
        "playtest",
        "Run scripts and local physics in a separate disposable process for up to 600 frames. Returns messages and final transforms. This executes the project scripts.",
        json!({"steps":{"type":"integer","minimum":1,"maximum":600},"player":{"type":"boolean"}}),
        &[],
        false,
        false,
    );
    add(
        "search_scripts",
        "search_scripts",
        "Find literal text in script sources. Returns up to 200 matching lines with paths and line numbers.",
        json!({"query":text}),
        &["query"],
        true,
        false,
    );
    add(
        "create_instance",
        "create",
        "Insert a class under a parent (default Workspace). For a Script, set Source in properties.",
        json!({"class":text,"parent":id,"name":text,"properties":props}),
        &["class"],
        false,
        false,
    );
    add(
        "set_properties",
        "set",
        "Apply typed properties to one instance in one undo step. Use get_instance for available properties.",
        json!({"id":id,"properties":props}),
        &["id", "properties"],
        false,
        false,
    );
    add(
        "write_script",
        "write_script",
        "Replace a script's Source. Pass expected_source from read_script to avoid overwriting concurrent changes.",
        json!({"id":id,"source":text,"expected_source":text}),
        &["id", "source"],
        false,
        false,
    );
    add(
        "select_instances",
        "select",
        "Replace the editor selection. An empty list clears it.",
        json!({"ids":ids}),
        &["ids"],
        false,
        false,
    );
    add(
        "reparent_instance",
        "reparent",
        "Move an instance under another parent. Descendant cycles are rejected.",
        json!({"id":id,"parent":id}),
        &["id", "parent"],
        false,
        false,
    );
    add(
        "duplicate_instance",
        "duplicate",
        "Clone a subtree, optionally under a different parent.",
        json!({"id":id,"parent":id}),
        &["id"],
        false,
        false,
    );
    add(
        "delete_instance",
        "delete",
        "Remove an instance and its descendants. Undo restores them.",
        json!({"id":id}),
        &["id"],
        false,
        false,
    );
    add(
        "batch_edit",
        "batch",
        "Apply operations atomically as one undo step. Use as on a create, then $alias as a later id or parent. Example: [{\"op\":\"create\",\"class\":\"Model\",\"as\":\"house\"},{\"op\":\"create\",\"parent\":\"$house\",\"class\":\"Part\"}].",
        json!({
            "operations":{"type":"array","minItems":1,"maxItems":5000,"items":{
                "type":"object","additionalProperties":false,"required":["op"],
                "properties":{"op":{"type":"string","enum":crate::edit::MUTATIONS},"class":text,"name":text,"as":text,"id":id,"ids":ids,"parent":id,"properties":props,"source":text,"expected_source":text}
            }}
        }),
        &["operations"],
        false,
        false,
    );
    add(
        "undo",
        "undo",
        "Undo the last document edit, including edits made by a human.",
        json!({}),
        &[],
        false,
        false,
    );
    add(
        "redo",
        "redo",
        "Redo the most recently undone edit.",
        json!({}),
        &[],
        false,
        false,
    );
    add(
        "save_project",
        "save",
        "Save only the current file. Requires a bound path. Replaces the on-disk file and keeps a local backup. Never publishes.",
        json!({}),
        &[],
        false,
        false,
    );
    add(
        "get_viewport",
        "viewport",
        "Capture a PNG of the open 3D viewport only.",
        json!({}),
        &[],
        true,
        true,
    );
    add(
        "focus_instance",
        "focus",
        "Frame an instance in the open 3D viewport.",
        json!({"id":id}),
        &["id"],
        false,
        true,
    );
    add(
        "get_output",
        "output",
        "Read recent local playtest messages from the Output dock.",
        json!({}),
        &[],
        true,
        true,
    );
    list
}

pub fn tools(live: bool, read_only: bool) -> Value {
    let tools:Vec<_>=catalog().into_iter().filter(|t|(!t.live||live)&&(!read_only||t.read_only)).map(|t|
        json!({"name":t.name,"description":t.description,"inputSchema":t.schema,
            "annotations":{"readOnlyHint":t.read_only,"destructiveHint":!t.read_only && !matches!(t.op,"select"|"focus"|"create"|"duplicate"),"openWorldHint":false}})
    ).collect();
    json!({"tools":tools})
}

fn validate(schema: &Value, value: &Value, path: &str) -> Result<()> {
    match schema["type"].as_str() {
        Some("object") => {
            let fields = value
                .as_object()
                .with_context(|| format!("{path} must be an object"))?;
            if let Some(keys) = schema["required"].as_array() {
                for key in keys {
                    let k = key.as_str().unwrap();
                    ensure!(fields.contains_key(k), "{path}.{k} is required");
                }
            }
            if schema["additionalProperties"] == false {
                for (k, v) in fields {
                    let spec = schema["properties"]
                        .get(k)
                        .with_context(|| format!("unexpected field: {path}.{k}"))?;
                    validate(spec, v, &format!("{path}.{k}"))?;
                }
            }
        }
        Some("array") => {
            let items = value
                .as_array()
                .with_context(|| format!("{path} must be an array"))?;
            let n = items.len() as u64;
            ensure!(
                n >= schema["minItems"].as_u64().unwrap_or(0)
                    && n <= schema["maxItems"].as_u64().unwrap_or(u64::MAX),
                "{path} has invalid length"
            );
            for (i, item) in items.iter().enumerate() {
                validate(&schema["items"], item, &format!("{path}[{i}]"))?;
            }
        }
        Some("integer") => {
            let n = value
                .as_u64()
                .with_context(|| format!("{path} must be a nonnegative integer"))?;
            ensure!(
                n >= schema["minimum"].as_u64().unwrap_or(0)
                    && n <= schema["maximum"].as_u64().unwrap_or(u64::MAX),
                "{path} out of range"
            );
        }
        Some("string") => ensure!(value.is_string(), "{path} must be text"),
        Some("boolean") => ensure!(value.is_boolean(), "{path} must be boolean"),
        _ => bail!("invalid tool schema"),
    }
    if let Some(en) = schema["enum"].as_array() {
        ensure!(en.contains(value), "invalid value for {path}");
    }
    Ok(())
}

pub fn command(params: &Value, live: bool, read_only: bool) -> Result<Value> {
    let name = params["name"].as_str().context("missing tool name")?;
    let tool = catalog()
        .into_iter()
        .find(|t| t.name == name && (!t.live || live) && (!read_only || t.read_only))
        .context("unknown or disabled tool")?;
    let mut args = params
        .get("arguments")
        .cloned()
        .unwrap_or_else(|| json!({}));
    validate(&tool.schema, &args, "arguments")?;
    args["op"] = json!(tool.op);
    Ok(args)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn tools_cannot_retarget_save_or_inject_operations() {
        for p in [
            json!({"name":"save_project","arguments":{"path":"/tmp/file.rbxl"}}),
            json!({"name":"list_instances","arguments":{"op":"open"}}),
            json!({"name":"batch_edit","arguments":{"operations":[{"op":"import_model","path":"file.rbxm"}]}}),
            json!({"name":"open","arguments":{}}),
            json!({"name":"create_instance","arguments":{"class":"Part","path":"a.rbxl"}}),
            json!({"name":"get_viewport"}),
        ] {
            assert!(command(&p, false, false).is_err());
        }
        assert!(command(&json!({"name":"undo"}), false, true).is_err());
        assert!(command(&json!({"name":"get_project"}), true, true).is_ok());
    }
}
