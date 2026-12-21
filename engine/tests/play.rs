use rsl_engine::{
    Editor,
    simulation::{self, Simulation},
};
use serde_json::{Value, json};

fn setup(text: &str) -> Editor {
    let mut doc = Editor::new("baseplate").unwrap();
    doc.request(&json!({"op":"create","class":"Script","parent":"ServerScriptService","properties":{"Source":text}})).unwrap();
    doc
}

fn no_errors(frame: &Value) {
    for msg in frame["messages"].as_array().unwrap() {
        assert_ne!(msg["level"], "error", "{}", msg["text"]);
    }
}

#[test]
fn syntax_check_uses_luau_types() {
    assert_eq!(
        simulation::check("local x: number = 1; x += 2")["valid"],
        true
    );
    assert_eq!(simulation::check("local x = )")["valid"], false);
}

#[test]
fn events_modules_and_coroutines() {
    let mut e = setup(
        r#"
        assert(io == nil and loadstring == nil and os.execute == nil and dofile == nil)
        local m=require(game:GetService("ReplicatedStorage").Helper)
        local count=0
        local c=game:GetService("RunService").Heartbeat:Connect(function(dt) count+=1 end)
        local p=Instance.new("Part", workspace)
        p.Name="Marker"
        p.Anchored=true
        p.Position=Vector3.new(12,4,0)
        p:GetPropertyChangedSignal("Color"):Connect(function() print("changed") end)
        p.Color=Color3.fromRGB(20,30,40)
        task.wait(0.1)
        c:Disconnect()
        assert(count>=5 and count<=7)
        warn(m(9))
    "#,
    );
    e.request(&json!({"op":"create","class":"ModuleScript","name":"Helper","parent":"ReplicatedStorage","properties":{"Source":"return function(n: number) return n*2 end"}})).unwrap();
    let mut run = Simulation::new(&e.dom, false).unwrap();
    let frame = run.tick(&json!({"steps":12})).unwrap();
    no_errors(&frame);
    assert_eq!(frame["messages"][0]["text"], "changed");
    assert_eq!(frame["messages"][1]["text"], "18");
    assert_eq!(
        e.request(&json!({"op":"list","query":"Marker"})).unwrap()["total"],
        0
    );
}

#[test]
fn gravity_contacts_and_color_change() {
    let e = setup(
        r#"
        local p = Instance.new("Part",workspace)
        p.Name="Drop"
        p.Shape=Enum.PartType.Ball
        p.Size=Vector3.new(2,2,2)
        p.Position=Vector3.new(20,14,0)
        p.Anchored=false
        p.Touched:Connect(function(other)
            print(other.Name)
            p.Color=Color3.fromRGB(255,60,78)
        end)
    "#,
    );
    let mut run = Simulation::new(&e.dom, false).unwrap();
    let frame = run.tick(&json!({"steps":90})).unwrap();
    no_errors(&frame);
    assert_eq!(frame["messages"][0]["text"], "Baseplate");
    let ball = &frame["nodes"]
        .as_array()
        .unwrap()
        .iter()
        .find(|n| n["name"] == "Drop")
        .unwrap()["part"];
    assert_eq!(ball["color"], "#ff3c4e");
    assert_eq!(ball["shape"], "Ball");
    assert!((ball["cf"][1].as_f64().unwrap() - 1.).abs() < 0.05);
}

#[test]
fn play_spawns_a_controllable_character() {
    let e = setup(
        "game:GetService('Players').PlayerAdded:Connect(function(player) print(player.Character.Name) end)",
    );
    let mut run = Simulation::new(&e.dom, true).unwrap();
    let frame = run.tick(&json!({"steps":60})).unwrap();
    no_errors(&frame);
    assert_eq!(frame["messages"][0]["text"], "Player1");
    assert!((frame["player"]["position"][1].as_f64().unwrap() - 3.5).abs() < 0.1);
    let jumped = run
        .tick(&json!({"steps":4,"jump":true,"move":[1,0]}))
        .unwrap();
    assert!(jumped["player"]["position"][1].as_f64().unwrap() > 5.);
    assert!(jumped["player"]["position"][0].as_f64().unwrap() > 0.5);
}

#[test]
fn excessive_luau_execution_is_interrupted() {
    let e = setup("task.delay(0.01,function() while true do end end)");
    let mut run = Simulation::new(&e.dom, false).unwrap();
    let err = run.tick(&json!({"steps":3})).unwrap_err();
    assert!(
        err.to_string().contains("execution time exceeded"),
        "{err:#}"
    );
}
