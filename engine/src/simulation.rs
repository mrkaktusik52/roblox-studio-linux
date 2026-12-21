//! Single-use process for local play. No filesystem, network or host process
//! functions are installed into script environments. The GUI also enforces a
//! process timeout so a tight script cannot freeze the document or main window.
use crate::{
    physics::{DT, Input, Physics},
    scene, values,
};
use anyhow::{Context, Result, ensure};
use lune_roblox::instance::{Instance, instance_to_lua};
use mlua::{
    AnyUserData, Function, Lua, Table, Value as LuaValue, VmState,
    chunk::{ChunkMode, Compiler},
};
use rbx_dom_weak::{WeakDom, types::Ref};
use serde_json::{Value, json};
use std::{
    cell::{Cell, RefCell},
    rc::Rc,
    time::{Duration, Instant},
};

pub fn check(source: &str) -> Value {
    match Compiler::new().compile(source) {
        Ok(_) => json!({"valid":true}),
        Err(e) => json!({"valid":false,"diagnostic":e.to_string()}),
    }
}

pub struct Simulation {
    lua: Lua,
    scheduler: Table,
    game: Instance,
    workspace: Ref,
    player: Option<Ref>,
    physics: Physics,
    messages: Rc<RefCell<Vec<Value>>>,
    deadline: Rc<Cell<Instant>>,
    steps: u64,
}

impl Simulation {
    pub fn new(dom: &WeakDom, play: bool) -> Result<Self> {
        let game = Instance::new_orphaned("DataModel");
        game.set_name("game");
        game.with_dom_mut(|dest| {
            let roots = dom.clone_multiple_into_external(dom.root().children(), dest);
            for root in roots {
                dest.transfer_within(root, game.dom_ref);
            }
        });
        let lua = Lua::new();
        lua.set_memory_limit(128 * 1024 * 1024)?;
        let module = lune_roblox::module(lua.clone())?;
        let logger = Rc::new(RefCell::new(Vec::new()));
        let log = logger.clone();
        let report = lua.create_function(move |_, (level, msg): (String, mlua::LuaString)| {
            let mut messages = log.borrow_mut();
            if messages.len() < 250 {
                let message = msg.to_string_lossy();
                messages.push(
                    json!({"level":level,"text":message.chars().take(4000).collect::<String>()}),
                );
            }
            Ok(())
        })?;
        let compile = lua.create_function(|lua, (src, name, env): (String, String, Table)| {
            lua.load(src)
                .set_name(format!("@{name}"))
                .set_mode(ChunkMode::Text)
                .set_environment(env)
                .into_function()
        })?;
        let is_instance = lua.create_function(|_, value: LuaValue| {
            Ok(matches!(value,LuaValue::UserData(ref u) if u.is::<Instance>()))
        })?;
        lua.sandbox(true)?;
        let setup: Function = lua
            .load(include_str!("runtime.luau"))
            .set_name("@StudioRuntime")
            .eval()?;
        let deadline = Rc::new(Cell::new(Instant::now() + Duration::from_secs(2)));
        let limit = deadline.clone();
        lua.set_interrupt(move |_| {
            if Instant::now() >= limit.get() {
                return Err(mlua::Error::runtime("Luau execution time exceeded"));
            }
            Ok(VmState::Continue)
        });
        let scheduler: Table = setup.call((
            instance_to_lua(&lua, game)?,
            module,
            compile,
            report,
            is_instance,
            play,
        ))?;
        let workspace = game
            .find_child(|n| n.class == "Workspace")
            .context("workspace was not initialized")?
            .dom_ref;
        let start: Function = scheduler.get("start")?;
        deadline.set(Instant::now() + Duration::from_millis(750));
        let player = start
            .call::<Option<AnyUserData>>(())?
            .map(|p| p.borrow::<Instance>().map(|n| n.dom_ref))
            .transpose()?;
        Ok(Self {
            lua,
            scheduler,
            game,
            workspace,
            player,
            physics: Physics::default(),
            messages: logger,
            deadline,
            steps: 0,
        })
    }

    fn instance_value(&self, id: Ref) -> Result<LuaValue> {
        let n = Instance::new_opt(self.game.dom_id, id).context("instance is no longer present")?;
        Ok(instance_to_lua(&self.lua, n)?)
    }

    fn frame(&mut self, input: Input) -> Result<()> {
        self.deadline
            .set(Instant::now() + Duration::from_millis(120));
        self.scheduler.get::<Function>("step")?.call::<()>(DT)?;
        let contacts = self
            .game
            .with_dom_mut(|dom| self.physics.step(dom, self.workspace, self.player, input))?;
        self.deadline
            .set(Instant::now() + Duration::from_millis(120));
        let touch = self.scheduler.get::<Function>("touch")?;
        for (a, b, began) in contacts {
            if let (Ok(a), Ok(b)) = (self.instance_value(a), self.instance_value(b)) {
                touch.call::<()>((a, b, began))?;
            }
        }
        self.scheduler.get::<Function>("after")?.call::<()>(DT)?;
        self.steps += 1;
        Ok(())
    }

    pub fn tick(&mut self, args: &Value) -> Result<Value> {
        let steps = args["steps"].as_u64().unwrap_or(1);
        ensure!(steps <= 600, "at most 600 frames per request");
        self.deadline
            .set(Instant::now() + Duration::from_millis(150));
        if let Some(keys) = args["keys"].as_object() {
            for (key, value) in keys {
                self.scheduler
                    .get::<Function>("key")?
                    .call::<()>((key.as_str(), value.as_bool().unwrap_or(false)))?;
            }
        }
        if let Some(clicked) = args["click"].as_str()
            && let Ok(click) = self.instance_value(clicked.parse()?)
        {
            self.scheduler.get::<Function>("click")?.call::<()>(click)?;
        }
        let mut input = Input::default();
        for i in 0..2 {
            input.movement[i] = args["move"][i].as_f64().unwrap_or(0.).clamp(-1., 1.) as f32;
        }
        input.jump = args["jump"].as_bool().unwrap_or(false);
        for _ in 0..steps {
            self.frame(input)?;
            input.jump = false;
        }
        let (nodes, player) = self.game.with_dom(|dom| {
            let nodes = scene::nodes(dom, self.game.dom_ref);
            let player = self.player.and_then(|id| dom.get_by_ref(id)).map(|n| {
                json!({
                    "id":n.referent(),"position":values::array(values::cf(n).position)
                })
            });
            (nodes, player)
        });
        Ok(
            json!({"nodes":nodes,"root":self.game.dom_ref,"messages":self.messages.take(),"player":player,"frame":self.steps}),
        )
    }
}

impl Drop for Simulation {
    fn drop(&mut self) {
        self.game.destroy();
    }
}

/// The MCP client can request a bounded test of the current in-memory tree.
/// Launch the installed companion binary directly, with no shell or file
/// arguments chosen by the client. Never inherit cloud keys in the worker.
pub fn playtest(dom: &WeakDom, args: &Value) -> Result<Value> {
    use std::{
        io::{Read, Write},
        process::{Command, Stdio},
    };
    let frames = args["steps"].as_u64().unwrap_or(60);
    ensure!((1..=600).contains(&frames), "invalid step count");
    let mut scene = tempfile::Builder::new().suffix(".rbxl").tempfile()?;
    scene.write_all(&crate::storage::verified_bytes(
        dom,
        dom.root().children(),
        false,
    )?)?;
    let out = tempfile::NamedTempFile::new()?;
    let err = tempfile::NamedTempFile::new()?;
    let mut command = Command::new(std::env::current_exe()?.with_file_name("rsl-engine"));
    command
        .env_clear()
        .arg("test")
        .arg(scene.path())
        .arg(frames.to_string());
    if args["player"] == true {
        command.arg("--play");
    }
    let mut child = command
        .stdin(Stdio::null())
        .stdout(out.reopen()?)
        .stderr(err.reopen()?)
        .spawn()?;
    let deadline = Instant::now() + Duration::from_secs(8);
    loop {
        if let Some(status) = child.try_wait()? {
            if !status.success() {
                let mut reason = String::new();
                err.reopen()?.take(4096).read_to_string(&mut reason)?;
                anyhow::bail!("playtest failed: {reason}");
            }
            return Ok(serde_json::from_reader(
                out.reopen()?.take(8 * 1024 * 1024),
            )?);
        }
        if Instant::now() >= deadline {
            let _ = child.kill();
            let _ = child.wait();
            anyhow::bail!("playtest exceeded the 8 second limit");
        }
        std::thread::sleep(Duration::from_millis(10));
    }
}
