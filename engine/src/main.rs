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

fn main() -> Result<()> {
    storage::init_log();
    let args: Vec<_> = std::env::args().skip(1).collect();
    match args.first().map(String::as_str) {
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
        _ => bail!("Usage: rsl-engine serve | inspect FILE | convert INPUT OUTPUT"),
    }
}
