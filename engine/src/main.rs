use anyhow::{Result, bail, ensure};
use rsl_engine::{Editor, reply, storage};
use serde_json::{Value, json};
use std::{
    io::{self, BufRead, Write},
    path::Path,
};

fn run(mut editor: Editor) -> Result<()> {
    let mut out = io::stdout().lock();
    for line in io::stdin().lock().lines() {
        let line = line?;
        let data = match serde_json::from_str::<Value>(&line) {
            Ok(msg) => reply(&mut editor, &msg),
            Err(err) => json!({"error":err.to_string()}),
        };
        serde_json::to_writer(&mut out, &data)?;
        out.write_all(b"\n")?;
        out.flush()?;
    }
    Ok(())
}

fn simulate(path: &Path, play: bool) -> Result<()> {
    let editor = Editor::open(path)?;
    let mut sim = rsl_engine::simulation::Simulation::new(&editor.dom, play)?;
    let mut out = io::stdout().lock();
    for line in io::stdin().lock().lines() {
        let args = serde_json::from_str::<Value>(&line?)?;
        let frame = sim
            .tick(&args)
            .unwrap_or_else(|e| json!({"error":format!("{e:#}")}));
        serde_json::to_writer(&mut out, &frame)?;
        out.write_all(b"\n")?;
        out.flush()?;
    }
    Ok(())
}

fn main() -> Result<()> {
    storage::init_log();
    let args: Vec<_> = std::env::args().skip(1).collect();
    match args.first().map(String::as_str) {
        Some("test") if args.len() >= 3 => {
            let editor = Editor::open(Path::new(&args[1]))?;
            let mut simulation = rsl_engine::simulation::Simulation::new(
                &editor.dom,
                args.get(3).is_some_and(|s| s == "--play"),
            )?;
            let mut frame = simulation.tick(&json!({"steps":args[2].parse::<u64>()?}))?;
            let all = frame["nodes"].take();
            frame["nodes"] = json!(
                all.as_array()
                    .unwrap()
                    .iter()
                    .filter(|n| n.get("part").is_some())
                    .take(100)
                    .collect::<Vec<_>>()
            );
            println!("{frame}");
            Ok(())
        }
        Some("simulate") if args.len() >= 2 => simulate(
            Path::new(&args[1]),
            args.get(2).is_some_and(|s| s == "--play"),
        ),
        Some("serve") => run(Editor::new("baseplate")?),
        Some("inspect") if args.len() == 2 => {
            let mut editor = Editor::open(Path::new(&args[1]))?;
            println!(
                "{}",
                serde_json::to_string_pretty(&editor.request(&json!({"op":"list","limit":1000}))?)?
            );
            Ok(())
        }
        Some("convert") if args.len() == 3 => {
            let mut editor = Editor::open(Path::new(&args[1]))?;
            ensure!(!Path::new(&args[2]).exists(), "destination exists");
            println!("{}", editor.request(&json!({"op":"save","path":args[2]}))?);
            Ok(())
        }
        _ => bail!(
            "Usage: rsl-engine serve | inspect FILE | convert INPUT OUTPUT | simulate FILE [--play]"
        ),
    }
}
