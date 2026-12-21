use rsl_engine::{Editor, scene, storage};
use serde_json::{Value, json};
use std::fs;

fn call(e: &mut Editor, args: Value) -> Value {
    e.request(&args)
        .unwrap_or_else(|err| panic!("{args}: {err:#}"))
}

#[test]
fn formats_preserve_typed_properties_and_links() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Editor::new("baseplate").unwrap();
    let id = call(
        &mut e,
        json!({"op":"create","class":"Part","name":"Маяк","properties":{
            "Shape":"Cylinder","Anchored":false,"Orientation":[10,45,-25],"Position":[1,3,-7],
            "Size":[3,4,5],"Material":"Neon","Color":"#ff9912","Tags":["Spawn","Test"],
            "Attributes":{"Damage":{"Float64":4.5},"Visible":{"Bool":true}}
        }}),
    )["id"]
        .clone();
    call(
        &mut e,
        json!({"op":"create","class":"ObjectValue","properties":{"Value":id}}),
    );
    let code = "-- test\nlocal x: number = 4\nprint('привет',x)\n";
    call(
        &mut e,
        json!({"op":"create","class":"Script","parent":"ServerScriptService","properties":{"Source":code}}),
    );
    for fmt in ["rbxl", "rbxlx"] {
        let path = dir.path().join(format!("test.{fmt}"));
        call(&mut e, json!({"op":"save","path":path}));
        let mut read = Editor::open(&path).unwrap();
        let data = call(&mut read, json!({"op":"inspect","id":"Workspace.Маяк"}));
        let p = &data["properties"];
        assert_eq!(p["Color"]["value"], "#ff9912");
        assert_eq!(p["Material"]["value"], "Neon");
        assert_eq!(p["Shape"]["value"], "Cylinder");
        assert_eq!(p["Tags"]["value"], json!(["Spawn", "Test"]));
        assert_eq!(p["Attributes"]["value"]["Damage"]["Float64"], 4.5);
        assert!((p["Orientation"]["value"][1].as_f64().unwrap() - 45.).abs() < 0.0001);
        assert_eq!(p["Position"]["value"][1], 3.0);
        let object = call(
            &mut read,
            json!({"op":"inspect","id":"Workspace.ObjectValue"}),
        );
        assert_eq!(object["properties"]["Value"]["value"], data["id"]);
        assert_eq!(
            call(
                &mut read,
                json!({"op":"read_script","id":"ServerScriptService.Script"})
            )["source"],
            code
        );
    }
}

#[test]
fn atomic_batches_and_history_preserve_ids_and_revisions() {
    let mut e = Editor::new("empty").unwrap();
    let created = call(
        &mut e,
        json!({"op":"batch","operations":[
            {"op":"create","class":"Folder","name":"A","as":"a"},
            {"op":"create","class":"Part","name":"B","parent":"$a"}
        ]}),
    );
    let before = call(&mut e, json!({"op":"snapshot"}));
    assert!(
        e.request(&json!({"op":"batch","operations":[
            {"op":"set","id":"Workspace.A.B","properties":{"Name":"Bad"}},
            {"op":"set","id":"Workspace.A.Bad","properties":{"Size":[0,1,1]}}
        ]}))
        .is_err()
    );
    assert_eq!(before, call(&mut e, json!({"op":"snapshot"})));
    assert!(
        e.request(&json!({"op":"reparent","id":"Workspace.A","parent":"Workspace.A.B"}))
            .is_err()
    );
    assert!(e.request(&json!({"op":"delete","id":"Workspace"})).is_err());
    assert!(
        e.request(&json!({"op":"delete","id":"Workspace.A","expected_revision":0}))
            .is_err()
    );
    call(
        &mut e,
        json!({"op":"set","id":"Workspace.A.B","properties":{"Position":[3,4,5]}}),
    );
    call(
        &mut e,
        json!({"op":"delete","ids":["Workspace.A.B","Workspace.A"]}),
    );
    for _ in 0..3 {
        call(&mut e, json!({"op":"undo"}));
    }
    assert!(!e.dirty());
    for _ in 0..2 {
        call(&mut e, json!({"op":"redo"}));
    }
    assert_eq!(
        scene::resolve(&e.dom, "Workspace.A").unwrap().to_string(),
        created["aliases"]["a"]
    );
    assert_eq!(
        call(&mut e, json!({"op":"inspect","id":"Workspace.A.B"}))["properties"]["Position"]["value"]
            [1],
        4.0
    );
}

#[test]
fn a_failed_multi_edit_changes_nothing() {
    let mut e = Editor::new("baseplate").unwrap();
    let before = call(&mut e, json!({"op":"snapshot"}));
    assert!(e.request(&json!({"op":"set","ids":["Workspace.SpawnLocation","Lighting"],"properties":{"Anchored":false}})).is_err());
    assert_eq!(before, call(&mut e, json!({"op":"snapshot"})));
    for value in [
        json!([1, 0, 1]),
        json!([1, 1]),
        json!([1, 1, 1e99]),
        json!("4,1,4"),
    ] {
        assert!(
            e.request(
                &json!({"op":"set","id":"Workspace.SpawnLocation","properties":{"Size":value}})
            )
            .is_err()
        );
    }
}

#[test]
fn models_import_export_and_duplicate_internal_references() {
    let dir = tempfile::tempdir().unwrap();
    for fmt in ["rbxm", "rbxmx"] {
        let path = dir.path().join(format!("model.{fmt}"));
        let mut e = Editor::new("baseplate").unwrap();
        let id = call(&mut e, json!({"op":"create","class":"Part"}))["id"].clone();
        let link = call(
            &mut e,
            json!({"op":"create","class":"ObjectValue","properties":{"Value":id}}),
        )["id"]
            .clone();
        let dup = call(&mut e, json!({"op":"duplicate","ids":[id,link]}));
        assert!(scene::resolve(&e.dom, "Workspace.Part").is_err());
        assert_eq!(
            call(&mut e, json!({"op":"inspect","id":dup["ids"][1]}))["properties"]["Value"]["value"],
            dup["ids"][0]
        );
        call(
            &mut e,
            json!({"op":"export_model","ids":[id,link],"path":path}),
        );
        let mut empty = Editor::new("empty").unwrap();
        let imported = call(&mut empty, json!({"op":"import_model","path":path}));
        assert_eq!(
            call(
                &mut empty,
                json!({"op":"inspect","id":"Workspace.ObjectValue"})
            )["properties"]["Value"]["value"],
            imported["ids"][0]
        );
        call(&mut empty, json!({"op":"group","ids":imported["ids"]}));
        assert!(scene::resolve(&empty.dom, "Workspace.Model.Part").is_ok());
        call(&mut empty, json!({"op":"ungroup","id":"Workspace.Model"}));
        assert!(scene::resolve(&empty.dom, "Workspace.Part").is_ok());
    }
}

#[test]
fn save_preserves_bytes_and_checks_disk_changes() {
    let dir = tempfile::tempdir().unwrap();
    let path = dir.path().join("file.rbxl");
    let mut e = Editor::new("baseplate").unwrap();
    call(&mut e, json!({"op":"save","path":path}));
    let bytes = fs::read(&path).unwrap();
    let copy = dir.path().join("copy.rbxl");
    let mut e = Editor::open(&path).unwrap();
    call(&mut e, json!({"op":"save","path":copy}));
    assert_eq!(fs::read(&copy).unwrap(), bytes);
    call(&mut e, json!({"op":"create","class":"Part"}));
    call(&mut e, json!({"op":"save"}));
    assert_eq!(fs::read(dir.path().join("copy.rbxl.bak")).unwrap(), bytes);
    fs::write(&copy, "external changes").unwrap();
    assert!(e.request(&json!({"op":"save"})).is_err());
    assert_eq!(fs::read(&copy).unwrap(), b"external changes");
    assert!(e.request(&json!({"op":"open","path":copy})).is_err());
    assert!(scene::resolve(&e.dom, "Workspace.Part").is_ok());
    assert!(storage::format("notes.txt".as_ref()).is_err());
}

#[test]
fn model_with_unknown_xml_type_requires_save_as() {
    storage::init_log();
    let dir = tempfile::tempdir().unwrap();
    let file = dir.path().join("future.rbxmx");
    let xml = r#"<roblox version="4"><Item class="Part" referent="0"><Properties><FutureType name="New">42</FutureType></Properties></Item></roblox>"#;
    fs::write(&file, xml).unwrap();
    let mut editor = Editor::open(&file).unwrap();
    assert!(!editor.status()["warnings"].as_array().unwrap().is_empty());
    call(&mut editor, json!({"op":"create","class":"Folder"}));
    assert!(editor.request(&json!({"op":"save"})).is_err());
    assert_eq!(fs::read_to_string(&file).unwrap(), xml);
}
