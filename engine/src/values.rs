//! Conversion between typed Roblox properties and the editor protocol.
//! CFrames use GetComponents() order: XYZ followed by a row-major rotation.
use anyhow::{Context, Result, bail, ensure};
use glam::{EulerRot, Mat3};
use rbx_dom_weak::{Instance, WeakDom, types::*, ustr};
use rbx_reflection::{
    ClassTag, DataType, PropertyDescriptor, PropertyKind, PropertySerialization, PropertyTag,
    Scriptability,
};
use rbx_reflection_database::get_bundled as db;
use serde_json::{Map, Value, json};
use std::collections::BTreeMap;

pub fn is_a(class: &str, base: &str) -> bool {
    db().classes
        .get(class)
        .is_some_and(|c| db().superclasses_iter(c).any(|p| p.name == base))
}

pub fn is_service(class: &str) -> bool {
    db().classes
        .get(class)
        .is_some_and(|c| c.tags.contains(&ClassTag::Service))
}

pub fn creatable(class: &str) -> bool {
    db().classes.get(class).is_some_and(|c| {
        !c.tags.iter().any(|tag| {
            matches!(
                tag,
                ClassTag::NotCreatable
                    | ClassTag::NotBrowsable
                    | ClassTag::Deprecated
                    | ClassTag::Service
                    | ClassTag::Settings
                    | ClassTag::UserSettings
            )
        })
    })
}

pub fn classes() -> Value {
    let mut list: Vec<_> = db()
        .classes
        .keys()
        .filter(|name| creatable(name))
        .copied()
        .collect();
    list.sort_unstable();
    json!({"classes":list,"version":db().version})
}

fn descriptor(class: &str, name: &str) -> Option<&'static PropertyDescriptor<'static>> {
    db().superclasses_iter(db().classes.get(class)?)
        .find_map(|c| c.properties.get(name))
}

pub fn get<'a>(inst: &'a Instance, name: &str) -> Option<&'a Variant> {
    inst.properties
        .get(&ustr(name))
        .or_else(|| db().find_default_property(db().classes.get(inst.class.as_str())?, name))
}

pub fn bool_prop(inst: &Instance, key: &str, fallback: bool) -> bool {
    match get(inst, key) {
        Some(Variant::Bool(b)) => *b,
        _ => fallback,
    }
}

pub fn number(inst: &Instance, key: &str, fallback: f32) -> f32 {
    match get(inst, key) {
        Some(Variant::Float32(x)) => *x,
        Some(Variant::Float64(x)) => *x as f32,
        Some(Variant::Int32(x)) => *x as f32,
        _ => fallback,
    }
}

pub fn cf(inst: &Instance) -> CFrame {
    match get(inst, "CFrame") {
        Some(Variant::CFrame(c)) => *c,
        _ => CFrame::identity(),
    }
}

pub fn size(inst: &Instance) -> Vector3 {
    match get(inst, "Size") {
        Some(Variant::Vector3(v)) => *v,
        _ => Vector3::new(4., 1., 2.),
    }
}

pub fn array(v: Vector3) -> [f32; 3] {
    [v.x, v.y, v.z]
}

pub fn rotation(m: Matrix3) -> Mat3 {
    Mat3::from_cols_array_2d(&[array(m.x), array(m.y), array(m.z)]).transpose()
}

pub fn matrix(m: Mat3) -> Matrix3 {
    let [x, y, z] = m.transpose().to_cols_array_2d();
    let v = |a: [f32; 3]| Vector3::new(a[0], a[1], a[2]);
    Matrix3::new(v(x), v(y), v(z))
}

pub fn components(c: CFrame) -> [f32; 12] {
    let m = c.orientation;
    let p = c.position;
    [
        p.x, p.y, p.z, m.x.x, m.x.y, m.x.z, m.y.x, m.y.y, m.y.z, m.z.x, m.z.y, m.z.z,
    ]
}

pub fn enum_name(ty: &str, value: u32) -> Option<&'static str> {
    db().enums
        .get(ty)?
        .items
        .iter()
        .filter_map(|(k, &v)| (v == value).then_some(*k))
        .min()
}

fn color(v: Color3uint8) -> Value {
    json!(format!("#{:02x}{:02x}{:02x}", v.r, v.g, v.b))
}

fn as_json(v: &Variant, en: Option<&str>) -> Option<Value> {
    use Variant as V;
    Some(match v {
        V::String(x) => json!(x),
        V::Bool(x) => json!(x),
        V::Float32(x) => json!(x),
        V::Float64(x) => json!(x),
        V::Int32(x) => json!(x),
        V::Int64(x) => json!(x.to_string()),
        V::Vector2(x) => json!([x.x, x.y]),
        V::Vector3(x) => json!(array(*x)),
        V::CFrame(x) => json!(components(*x)),
        V::Color3(x) => color((*x).into()),
        V::Color3uint8(x) => color(*x),
        V::Enum(x) => en
            .and_then(|e| enum_name(e, x.to_u32()))
            .map_or_else(|| json!(x.to_u32()), |s| json!(s)),
        V::EnumItem(x) => json!(enum_name(&x.ty, x.value)),
        V::BrickColor(x) => json!(x.to_string()),
        V::ContentId(x) => json!(x.as_str()),
        V::Content(x) if x.as_object().is_none() => json!(x.as_uri().unwrap_or_default()),
        V::Ref(x) => {
            if x.is_some() {
                json!(x)
            } else {
                Value::Null
            }
        }
        V::UDim(x) => json!([x.scale, x.offset]),
        V::UDim2(x) => json!([x.x.scale, x.x.offset, x.y.scale, x.y.offset]),
        V::NumberRange(x) => json!([x.min, x.max]),
        V::Rect(x) => json!([x.min.x, x.min.y, x.max.x, x.max.y]),
        V::Tags(tags) => json!(tags),
        V::Attributes(a) => json!(a),
        _ => return None,
    })
}

pub fn prop_json(inst: &Instance, name: &str) -> Option<Value> {
    let ty = descriptor(inst.class.as_str(), name).and_then(|d| match d.data_type {
        DataType::Enum(e) => Some(e),
        _ => None,
    });
    as_json(get(inst, name)?, ty)
}

fn editable(d: &PropertyDescriptor) -> bool {
    if matches!(
        d.name,
        "Tags"
            | "Attributes"
            | "Source"
            | "MeshContent"
            | "TextureContent"
            | "ImageContent"
            | "SoundContent"
    ) {
        return true;
    }
    matches!(
        d.kind,
        PropertyKind::Canonical {
            serialization: PropertySerialization::Serializes
                | PropertySerialization::SerializesAs(_)
        }
    ) && matches!(d.scriptability, Scriptability::ReadWrite)
        && !d.tags.iter().any(|t| {
            matches!(
                t,
                PropertyTag::Deprecated
                    | PropertyTag::Hidden
                    | PropertyTag::NotBrowsable
                    | PropertyTag::ReadOnly
            )
        })
}

// The inspector shows only properties it can safely write. Other values stay
// in the original DOM, including opaque binary data, shared strings and refs.
pub fn inspect(inst: &Instance) -> Value {
    let mut props = BTreeMap::new();
    props.insert("Name", json!({"type":"String","value":inst.name}));
    if let Some(class) = db().classes.get(inst.class.as_str()) {
        for parent in db().superclasses_iter(class) {
            for d in parent.properties.values() {
                if !editable(d) || props.contains_key(d.name) {
                    continue;
                }
                let Some(v) = prop_json(inst, d.name) else {
                    continue;
                };
                let mut row = json!({"type":format!("{:?}",d.data_type.ty()),"value":v,"declaredBy":parent.name});
                if let DataType::Enum(e) = d.data_type
                    && let Some(en) = db().enums.get(e)
                {
                    let mut keys: Vec<_> = en.items.keys().collect();
                    keys.sort_unstable();
                    row["choices"] = json!(keys);
                }
                props.insert(d.name, row);
            }
        }
        if is_a(class.name, "BasePart") {
            let frame = cf(inst);
            let (y, x, z) = rotation(frame.orientation).to_euler(EulerRot::YXZ);
            props.insert(
                "Position",
                json!({"type":"Vector3","value":array(frame.position)}),
            );
            props.insert(
                "Orientation",
                json!({"type":"Vector3","value":[x.to_degrees(),y.to_degrees(),z.to_degrees()]}),
            );
        }
    }
    json!({"id":inst.referent(),"name":inst.name,"class":inst.class.as_str(),"properties":props})
}

fn float(x: &Value) -> Result<f32> {
    let y = x.as_f64().context("expected a number")? as f32;
    ensure!(y.is_finite(), "number out of range");
    Ok(y)
}

fn vector<const N: usize>(v: &Value) -> Result<[f32; N]> {
    let items = v
        .as_array()
        .with_context(|| format!("expected an array of {N} numbers"))?;
    ensure!(items.len() == N, "expected {N} numbers");
    let mut result = [0.; N];
    for (dst, x) in result.iter_mut().zip(items) {
        *dst = float(x)?;
    }
    Ok(result)
}

fn vec3(v: &Value) -> Result<Vector3> {
    let [x, y, z] = vector(v)?;
    Ok(Vector3::new(x, y, z))
}

fn udim(v: &Value, at: usize) -> Result<UDim> {
    Ok(UDim::new(
        float(&v[at])?,
        v[at + 1]
            .as_i64()
            .context("expected integer offset")?
            .try_into()?,
    ))
}

fn parse_color(v: &Value) -> Result<Color3uint8> {
    let hex = v
        .as_str()
        .context("expected #rrggbb")?
        .strip_prefix('#')
        .context("expected #rrggbb")?;
    ensure!(
        hex.len() == 6 && hex.bytes().all(|c| c.is_ascii_hexdigit()),
        "expected #rrggbb"
    );
    let b = u32::from_str_radix(hex, 16)?.to_be_bytes();
    Ok(Color3uint8::new(b[1], b[2], b[3]))
}

pub fn validate_text(v: &Value) -> Result<&str> {
    let s = v.as_str().context("expected text")?;
    ensure!(
        s.len() <= 4 * 1024 * 1024
            && !s
                .chars()
                .any(|c| c < ' ' && !matches!(c, '\n' | '\t' | '\r')),
        "text too long or contains control characters"
    );
    Ok(s)
}

fn parse_value(
    dom: &WeakDom,
    inst: &Instance,
    d: &PropertyDescriptor,
    v: &Value,
) -> Result<Variant> {
    use VariantType as T;
    let key = d.name;
    let value =
        match d.data_type.ty() {
            T::Bool => Variant::Bool(v.as_bool().context("expected true or false")?),
            T::Float32 => {
                let n = float(v)?;
                if key.ends_with("Transparency") || key == "Reflectance" {
                    ensure!((0.0..=1.0).contains(&n), "expected 0 to 1");
                }
                if key == "Gravity" {
                    ensure!((0.0..=100_000.).contains(&n), "gravity out of range");
                }
                Variant::Float32(n)
            }
            T::Float64 => Variant::Float64(v.as_f64().context("expected number")?),
            T::Int32 => Variant::Int32(v.as_i64().context("expected integer")?.try_into()?),
            T::Int64 => Variant::Int64(if let Some(s) = v.as_str() {
                s.parse()?
            } else {
                v.as_i64().context("expected integer")?
            }),
            T::String => Variant::String(validate_text(v)?.into()),
            T::Vector3 => {
                let value = vec3(v)?;
                if key == "Size" && is_a(inst.class.as_str(), "BasePart") {
                    ensure!(
                        array(value).iter().all(|x| (0.001..=2048.).contains(x)),
                        "each size must be in [0.001, 2048] studs"
                    );
                }
                Variant::Vector3(value)
            }
            T::Vector2 => {
                let [x, y] = vector(v)?;
                Variant::Vector2(Vector2::new(x, y))
            }
            T::CFrame => {
                let [x, y, z, a, b, c, d, e, f, g, h, i] = vector(v)?;
                let m = Matrix3::new(
                    Vector3::new(a, b, c),
                    Vector3::new(d, e, f),
                    Vector3::new(g, h, i),
                );
                let r = rotation(m);
                ensure!(
                    (r.determinant() - 1.).abs() < 0.002
                        && (r.transpose() * r).abs_diff_eq(Mat3::IDENTITY, 0.002),
                    "CFrame rotation must be orthonormal"
                );
                Variant::CFrame(CFrame::new(Vector3::new(x, y, z), m))
            }
            T::Color3 if key == "Color" && is_a(inst.class.as_str(), "BasePart") => {
                Variant::Color3uint8(parse_color(v)?)
            }
            T::Color3 => Variant::Color3(parse_color(v)?.into()),
            T::Color3uint8 => Variant::Color3uint8(parse_color(v)?),
            T::BrickColor => Variant::BrickColor(
                BrickColor::from_name(validate_text(v)?).context("unknown BrickColor")?,
            ),
            T::Enum => {
                let DataType::Enum(ty) = d.data_type else {
                    bail!("missing enum type")
                };
                let en = db().enums.get(ty).context("missing enumeration")?;
                let value = if let Some(s) = v.as_str() {
                    *en.items
                        .get(s)
                        .with_context(|| format!("unknown {ty} value '{s}'"))?
                } else {
                    let x = v
                        .as_u64()
                        .context("expected enumeration name or number")?
                        .try_into()?;
                    ensure!(en.items.values().any(|i| *i == x), "unknown {ty} value");
                    x
                };
                Variant::Enum(Enum::from_u32(value))
            }
            T::Ref => {
                let id = if v.is_null() || v.as_str() == Some("") {
                    Ref::none()
                } else {
                    validate_text(v)?.parse()?
                };
                ensure!(
                    id.is_none() || (dom.get_by_ref(id).is_some() && id != dom.root_ref()),
                    "reference does not exist"
                );
                Variant::Ref(id)
            }
            T::ContentId => Variant::ContentId(validate_text(v)?.into()),
            T::Content => Variant::Content(if v == "" {
                Content::none()
            } else {
                Content::from_uri(validate_text(v)?)
            }),
            T::UDim => {
                ensure!(
                    v.as_array().is_some_and(|a| a.len() == 2),
                    "expected scale,offset"
                );
                Variant::UDim(udim(v, 0)?)
            }
            T::UDim2 => {
                ensure!(
                    v.as_array().is_some_and(|a| a.len() == 4),
                    "expected scaleX,offsetX,scaleY,offsetY"
                );
                Variant::UDim2(UDim2::new(udim(v, 0)?, udim(v, 2)?))
            }
            T::NumberRange => {
                let [a, b] = vector(v)?;
                ensure!(a <= b, "range is reversed");
                Variant::NumberRange(NumberRange::new(a, b))
            }
            T::Rect => {
                let [a, b, c, d] = vector(v)?;
                Variant::Rect(Rect::new(Vector2::new(a, b), Vector2::new(c, d)))
            }
            T::Tags => {
                let tags: Vec<String> = serde_json::from_value(v.clone())?;
                ensure!(
                    tags.iter().all(|s| !s.is_empty() && !s.contains('\0')),
                    "invalid tag"
                );
                Variant::Tags(tags.into())
            }
            T::Attributes => {
                let a: Attributes = serde_json::from_value(v.clone())?;
                for (name, _) in a.iter() {
                    ensure!(
                        !name.is_empty()
                            && name.len() <= 100
                            && !name.starts_with("RBX")
                            && name.bytes().all(|c| c.is_ascii_alphanumeric()
                                || matches!(c, b'_' | b'.' | b'-' | b'/')),
                        "invalid attribute name"
                    );
                }
                a.to_writer(Vec::new())?;
                Variant::Attributes(a)
            }
            other => bail!("editing {other:?} is unsupported"),
        };
    Ok(value)
}

pub fn set(dom: &mut WeakDom, id: Ref, props: &Map<String, Value>) -> Result<()> {
    let class = dom
        .get_by_ref(id)
        .context("missing instance")?
        .class
        .as_str();
    let part = is_a(class, "BasePart");
    ensure!(
        !(part
            && props.contains_key("CFrame")
            && (props.contains_key("Position") || props.contains_key("Orientation"))),
        "provide either CFrame or Position/Orientation"
    );
    for (key, v) in props {
        let inst = dom.get_by_ref(id).unwrap();
        let (key, value) = match key.as_str() {
            "Name" => {
                let name = validate_text(v)?;
                ensure!(name.len() <= 1024, "name too long");
                dom.get_by_ref_mut(id).unwrap().name = name.to_owned();
                continue;
            }
            "Position" if part => {
                let mut frame = cf(inst);
                frame.position = vec3(v)?;
                ("CFrame", Variant::CFrame(frame))
            }
            "Orientation" if part => {
                let [x, y, z] = vector(v)?;
                let mut frame = cf(inst);
                frame.orientation = matrix(Mat3::from_euler(
                    EulerRot::YXZ,
                    y.to_radians(),
                    x.to_radians(),
                    z.to_radians(),
                ));
                ("CFrame", Variant::CFrame(frame))
            }
            "Enabled" if is_a(class, "BaseScript") => (
                "Disabled",
                Variant::Bool(!v.as_bool().context("expected boolean")?),
            ),
            name => {
                let d = descriptor(class, name)
                    .with_context(|| format!("unknown property {class}.{name}"))?;
                ensure!(
                    editable(d),
                    "{class}.{name} is read-only or not serializable"
                );
                (
                    name,
                    parse_value(dom, inst, d, v).with_context(|| format!("{class}.{name}"))?,
                )
            }
        };
        dom.get_by_ref_mut(id)
            .unwrap()
            .properties
            .insert(ustr(key), value);
    }
    Ok(())
}
