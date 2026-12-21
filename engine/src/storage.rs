//! File handling is shared by the GUI, CLI and MCP process. Only the GUI or
//! CLI can bind a path. Tools can save the bound document but cannot retarget it.
use anyhow::{Context, Result, bail, ensure};
use rbx_dom_weak::{
    WeakDom,
    types::{Ref, Variant},
    ustr,
};
use serde_json::{Value, json};
use std::{
    cell::RefCell,
    fs,
    io::{BufReader, Read, Write},
    path::{Path, PathBuf},
};
use tempfile::NamedTempFile;

const MAX_FILE: u64 = 512 * 1024 * 1024;

thread_local! {
    static WARNINGS: RefCell<Vec<String>> = const { RefCell::new(Vec::new()) };
}

struct FileLog;
impl log::Log for FileLog {
    fn enabled(&self, m: &log::Metadata) -> bool {
        m.level() <= log::Level::Warn && m.target().starts_with("rbx_")
    }
    fn log(&self, r: &log::Record) {
        if self.enabled(r.metadata()) {
            WARNINGS.with_borrow_mut(|warnings| {
                if warnings.len() < 32 {
                    warnings.push(format!("{}", r.args()).chars().take(400).collect())
                }
            });
        }
    }
    fn flush(&self) {}
}

pub fn init_log() {
    if log::set_logger(&FileLog).is_ok() {
        log::set_max_level(log::LevelFilter::Warn);
    }
}

pub fn take_warnings() -> Vec<String> {
    WARNINGS.with_borrow_mut(std::mem::take)
}

pub fn format(path: &Path) -> Result<(bool, bool)> {
    let ext = path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or_default()
        .to_ascii_lowercase();
    ensure!(
        matches!(ext.as_str(), "rbxl" | "rbxlx" | "rbxm" | "rbxmx"),
        "expected a .rbxl, .rbxlx, .rbxm or .rbxmx file"
    );
    Ok((ext.ends_with('x'), ext.starts_with("rbxm")))
}

pub fn read(path: &Path) -> Result<Vec<u8>> {
    let file = fs::File::open(path)?;
    let meta = file.metadata()?;
    ensure!(
        meta.is_file() && meta.len() <= MAX_FILE,
        "expected a regular file up to 512 MiB"
    );
    let mut buffer = Vec::new();
    file.take(MAX_FILE + 1).read_to_end(&mut buffer)?;
    ensure!(buffer.len() as u64 <= MAX_FILE, "file too large");
    Ok(buffer)
}

pub fn decode(bytes: &[u8]) -> Result<WeakDom> {
    let reader = BufReader::new(bytes);
    let result = if bytes.starts_with(b"<roblox!") {
        rbx_binary::from_reader(reader).context("could not read Roblox binary")?
    } else {
        rbx_xml::from_reader(
            reader,
            rbx_xml::DecodeOptions::new()
                .property_behavior(rbx_xml::DecodePropertyBehavior::ReadUnknown),
        )
        .context("could not read Roblox XML")?
    };
    Ok(result)
}

pub fn encode(dom: &WeakDom, roots: &[Ref], xml: bool) -> Result<Vec<u8>> {
    let mut bytes = Vec::new();
    if xml {
        rbx_xml::to_writer(
            &mut bytes,
            dom,
            roots,
            rbx_xml::EncodeOptions::new()
                .property_behavior(rbx_xml::EncodePropertyBehavior::WriteUnknown),
        )?;
    } else {
        rbx_binary::to_writer(&mut bytes, dom, roots)?;
    }
    Ok(bytes)
}

fn verify(dom: &WeakDom, roots: &[Ref], data: &[u8]) -> Result<()> {
    let check = decode(data).context("refusing to write an unreadable document")?;
    let mut queue: Vec<_> = roots
        .iter()
        .copied()
        .zip(check.root().children().iter().copied())
        .collect();
    ensure!(
        roots.len() == check.root().children().len(),
        "root count changed on save"
    );
    let mut links = std::collections::HashMap::new();
    while let Some((a, b)) = queue.pop() {
        let old = dom.get_by_ref(a).context("missing instance")?;
        let new = check.get_by_ref(b).context("missing saved instance")?;
        ensure!(
            old.name == new.name
                && old.class == new.class
                && old.children().len() == new.children().len(),
            "hierarchy changed during serialization near {}",
            old.name
        );
        for key in ["Source", "Tags", "Attributes"] {
            if let Some(value) = old.properties.get(&ustr(key)) {
                let other = new.properties.get(&ustr(key));
                // Attributes in a Roblox file store strings as byte strings.
                let same = match (value, other) {
                    (Variant::Attributes(x), Some(Variant::Attributes(y))) => {
                        let (mut a, mut b) = (Vec::new(), Vec::new());
                        x.to_writer(&mut a)?;
                        y.to_writer(&mut b)?;
                        a == b
                    }
                    _ => Some(value) == other,
                };
                ensure!(
                    same,
                    "{}.{} changed during file verification",
                    old.name,
                    key
                );
            }
        }
        queue.extend(
            old.children()
                .iter()
                .copied()
                .zip(new.children().iter().copied()),
        );
        links.insert(a, b);
    }
    for (a, b) in &links {
        let src = dom.get_by_ref(*a).unwrap();
        let dst = check.get_by_ref(*b).unwrap();
        for (k, v) in &src.properties {
            if let Variant::Ref(target) = v
                && let Some(expected) = links.get(target)
            {
                ensure!(
                    dst.properties.get(k) == Some(&Variant::Ref(*expected)),
                    "{}.{} reference changed",
                    src.name,
                    k
                );
            }
        }
    }
    Ok(())
}

pub fn verified_bytes(dom: &WeakDom, roots: &[Ref], xml: bool) -> Result<Vec<u8>> {
    take_warnings();
    let data = encode(dom, roots, xml)?;
    ensure!(data.len() as u64 <= MAX_FILE, "output exceeds file limit");
    verify(dom, roots, &data)?;
    let warnings = take_warnings();
    ensure!(
        warnings.is_empty(),
        "serialization warnings: {}",
        warnings.join("\n")
    );
    Ok(data)
}

#[derive(Default)]
pub struct Binding {
    pub path: Option<PathBuf>,
    pub original: Vec<u8>,
    pub warnings: Vec<String>,
}

impl Binding {
    pub fn open(path: &Path) -> Result<(WeakDom, Self)> {
        format(path)?;
        ensure!(
            !path.is_symlink(),
            "open the real file instead of a symbolic link"
        );
        let path = path.canonicalize()?;
        let bytes = read(&path)?;
        take_warnings();
        let dom = decode(&bytes)?;
        let warnings = take_warnings();
        Ok((
            dom,
            Self {
                path: Some(path),
                original: bytes,
                warnings,
            },
        ))
    }

    pub fn target(&self, new: Option<&str>) -> Result<PathBuf> {
        let path = match new {
            Some(p) => PathBuf::from(p),
            None => self
                .path
                .clone()
                .context("save the project to a file first")?,
        };
        format(&path)?;
        ensure!(!path.is_symlink(), "refusing to replace a symbolic link");
        let dir = path
            .parent()
            .filter(|p| !p.as_os_str().is_empty())
            .unwrap_or(Path::new("."));
        Ok(dir
            .canonicalize()?
            .join(path.file_name().context("missing filename")?))
    }

    pub fn save(
        &mut self,
        dom: &WeakDom,
        new: Option<&str>,
        overwrite: bool,
        pristine: bool,
    ) -> Result<Value> {
        let target = self.target(new)?;
        let same = Some(&target) == self.path.as_ref();
        ensure!(
            !same || self.warnings.is_empty() || pristine,
            "this file has import warnings. Save a separate copy"
        );
        let xml = format(&target)?.0;
        let copy =
            pristine && !self.original.is_empty() && xml != self.original.starts_with(b"<roblox!");
        let data = if copy {
            self.original.clone()
        } else {
            verified_bytes(dom, dom.root().children(), xml)?
        };
        if same {
            ensure!(
                read(&target).context("cannot verify original")? == self.original,
                "file changed outside the editor. Save a copy or reopen"
            );
        }
        let backup = write_atomic(&target, &data, overwrite || same)?;
        self.path = Some(target.clone());
        self.original = data;
        if !copy {
            self.warnings.clear();
        }
        Ok(
            json!({"path":target,"bytes":self.original.len(),"backup":backup,"warnings":self.warnings}),
        )
    }
}

pub fn write_atomic(path: &Path, data: &[u8], overwrite: bool) -> Result<Option<PathBuf>> {
    let dir = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    ensure!(!path.is_symlink(), "cannot replace a symbolic link");
    let mut file = NamedTempFile::new_in(dir)?;
    file.write_all(data)?;
    file.as_file().sync_all()?;
    let mut backup = None;
    if path.try_exists()? {
        ensure!(overwrite, "destination already exists");
        let old = read(path)?;
        if old == data {
            return Ok(None);
        }
        let mut name = path.as_os_str().to_os_string();
        name.push(".bak");
        let bak = PathBuf::from(name);
        ensure!(!bak.is_symlink(), "backup is a symbolic link");
        if bak.try_exists()? {
            let previous = read(&bak)?;
            if previous != old && decode(&previous).is_err() {
                bail!("the backup path is occupied by a different file");
            }
        }
        let mut saved = NamedTempFile::new_in(dir)?;
        saved.write_all(&old)?;
        saved.as_file().sync_all()?;
        saved.persist(&bak)?;
        backup = Some(bak);
        file.as_file()
            .set_permissions(fs::metadata(path)?.permissions())?;
        file.persist(path)?;
    } else {
        file.persist_noclobber(path)?;
    }
    fs::File::open(dir)?.sync_all()?;
    Ok(backup)
}
