//! Fixed-step, disposable playtest world. Scripts own the instance tree, so
//! synchronize externally changed transforms before integrating each frame.
use crate::{
    scene,
    values::{self, bool_prop, number},
};
use anyhow::{Result, ensure};
use rapier3d::{
    na::{Matrix3 as Mat, UnitQuaternion},
    prelude::*,
};
use rbx_dom_weak::{
    WeakDom,
    types::{CFrame, Matrix3, Ref, Variant, Vector3},
    ustr,
};
use std::collections::{HashMap, HashSet};

pub const DT: f32 = 1. / 60.;
type Contacts = HashSet<(Ref, Ref)>;
pub type Touch = (Ref, Ref, bool);

#[derive(Clone, Copy, PartialEq)]
struct Shape {
    size: [f32; 3],
    kind: &'static str,
    fixed: bool,
    sensor: bool,
}

impl Shape {
    fn collider(self) -> ColliderBuilder {
        let [x, y, z] = self.size.map(|v| v.clamp(0.01, 4096.) * 0.5);
        let cube = || ColliderBuilder::cuboid(x, y, z);
        let builder = match self.kind {
            "Ball" => ColliderBuilder::ball(x.min(y).min(z)),
            "Cylinder" => ColliderBuilder::cylinder(x, y.min(z)).rotation(vector![
                0.,
                0.,
                std::f32::consts::FRAC_PI_2
            ]),
            "Wedge" | "CornerWedge" => {
                let mut points = vec![
                    point![-x, -y, -z],
                    point![x, -y, -z],
                    point![-x, -y, z],
                    point![x, -y, z],
                    point![x, y, z],
                ];
                if self.kind == "Wedge" {
                    points.push(point![-x, y, z]);
                }
                ColliderBuilder::convex_hull(&points).unwrap_or_else(cube)
            }
            _ => cube(),
        };
        builder.sensor(self.sensor).friction(0.65).restitution(0.15)
    }
}

struct Link {
    shape: Shape,
    handle: RigidBodyHandle,
    frame: CFrame,
    velocity: Vector3,
}

fn pose(c: CFrame) -> Isometry<Real> {
    let v = c.position;
    let m = c.orientation;
    let r = Mat::new(
        m.x.x, m.x.y, m.x.z, m.y.x, m.y.y, m.y.z, m.z.x, m.z.y, m.z.z,
    );
    Isometry::from_parts(
        Translation::new(v.x, v.y, v.z),
        UnitQuaternion::from_matrix_eps(&r, 1e-5, 10, UnitQuaternion::identity()),
    )
}

fn frame(p: &Isometry<Real>) -> CFrame {
    let r = p.rotation.to_rotation_matrix();
    let t = p.translation.vector;
    let row = |i: usize| Vector3::new(r[(i, 0)], r[(i, 1)], r[(i, 2)]);
    CFrame::new(
        Vector3::new(t.x, t.y, t.z),
        Matrix3::new(row(0), row(1), row(2)),
    )
}

#[derive(Default)]
pub struct Physics {
    pipeline: PhysicsPipeline,
    islands: IslandManager,
    broad: BroadPhaseMultiSap,
    narrow: NarrowPhase,
    bodies: RigidBodySet,
    colliders: ColliderSet,
    impulse: ImpulseJointSet,
    multibody: MultibodyJointSet,
    ccd: CCDSolver,
    links: HashMap<Ref, Link>,
    ids: HashMap<ColliderHandle, Ref>,
    joints: HashMap<Ref, (RigidBodyHandle, RigidBodyHandle, ImpulseJointHandle)>,
    contacts: Contacts,
    grounded: bool,
}

#[derive(Default, Clone, Copy)]
pub struct Input {
    pub movement: [f32; 2],
    pub jump: bool,
}

impl Physics {
    fn unlink(&mut self, id: Ref) {
        if let Some(link) = self.links.remove(&id) {
            for col in self.bodies[link.handle].colliders() {
                self.ids.remove(col);
            }
            self.bodies.remove(
                link.handle,
                &mut self.islands,
                &mut self.colliders,
                &mut self.impulse,
                &mut self.multibody,
                true,
            );
        }
    }

    fn synchronize(&mut self, dom: &WeakDom, workspace: Ref, player: Option<Ref>) -> Result<()> {
        let mut alive = HashSet::new();
        let mut welds = HashMap::new();
        for n in dom.descendants_of(workspace).skip(1) {
            let id = n.referent();
            if matches!(n.class.as_str(), "WeldConstraint" | "Weld" | "ManualWeld")
                && bool_prop(n, "Enabled", true)
                && let (Some(Variant::Ref(a)), Some(Variant::Ref(b))) =
                    (values::get(n, "Part0"), values::get(n, "Part1"))
                && a != b
            {
                welds.insert(id, (*a, *b));
            }
            if !values::is_a(n.class.as_str(), "BasePart") || n.class == "Terrain" {
                continue;
            }
            alive.insert(id);
            let shape = Shape {
                size: values::array(values::size(n)),
                kind: scene::part_shape(n),
                fixed: bool_prop(n, "Anchored", false),
                sensor: !bool_prop(n, "CanCollide", true),
            };
            let frame = values::cf(n);
            let velocity = match values::get(n, "Velocity") {
                Some(Variant::Vector3(v)) => *v,
                _ => Vector3::new(0., 0., 0.),
            };
            ensure!(
                values::components(frame)
                    .iter()
                    .chain(shape.size.iter())
                    .chain(values::array(velocity).iter())
                    .all(|v| v.is_finite() && v.abs() < 1e9),
                "invalid physics data on {}",
                n.name
            );
            let vel = vector![velocity.x, velocity.y, velocity.z];
            if let Some(link) = self.links.get_mut(&id)
                && link.shape == shape
            {
                let body = &mut self.bodies[link.handle];
                if link.frame != frame {
                    body.set_position(pose(frame), true);
                    link.frame = frame;
                }
                if link.velocity != velocity {
                    body.set_linvel(vel, true);
                    link.velocity = velocity;
                }
                continue;
            }
            self.unlink(id);
            let mut def = if shape.fixed {
                RigidBodyBuilder::fixed()
            } else {
                RigidBodyBuilder::dynamic().linvel(vel).ccd_enabled(true)
            };
            if Some(id) == player {
                def = def.lock_rotations();
            }
            let handle = self.bodies.insert(def.position(pose(frame)).build());
            let collider = self.colliders.insert_with_parent(
                shape.collider().build(),
                handle,
                &mut self.bodies,
            );
            self.ids.insert(collider, id);
            self.links.insert(
                id,
                Link {
                    shape,
                    handle,
                    frame,
                    velocity,
                },
            );
        }
        let removed: Vec<_> = self
            .links
            .keys()
            .filter(|id| !alive.contains(id))
            .copied()
            .collect();
        for id in removed {
            self.unlink(id);
        }
        self.joints.retain(|id, (a, b, joint)| {
            let keep = welds.get(id).is_some_and(|(x, y)| {
                self.links.get(x).is_some_and(|l| l.handle == *a)
                    && self.links.get(y).is_some_and(|l| l.handle == *b)
            });
            if !keep {
                self.impulse.remove(*joint, true);
            }
            keep
        });
        for (id, (x, y)) in welds {
            if self.joints.contains_key(&id) {
                continue;
            }
            if let (Some(a), Some(b)) = (self.links.get(&x), self.links.get(&y)) {
                let delta =
                    self.bodies[a.handle].position().inverse() * self.bodies[b.handle].position();
                let joint = FixedJointBuilder::new()
                    .local_frame1(delta)
                    .contacts_enabled(false);
                let handle = self.impulse.insert(a.handle, b.handle, joint, true);
                self.joints.insert(id, (a.handle, b.handle, handle));
            }
        }
        Ok(())
    }

    pub fn step(
        &mut self,
        dom: &mut WeakDom,
        workspace: Ref,
        player: Option<Ref>,
        input: Input,
    ) -> Result<Vec<Touch>> {
        self.synchronize(dom, workspace, player)?;
        let gravity =
            number(dom.get_by_ref(workspace).unwrap(), "Gravity", 196.2).clamp(0., 100000.);
        if let Some(id) = player
            && let Some(link) = self.links.get(&id)
        {
            let body = &mut self.bodies[link.handle];
            let mut v = *body.linvel();
            let [x, z] = input.movement;
            let humanoid = dom
                .get_by_ref(id)
                .and_then(|n| dom.get_by_ref(n.parent()))
                .and_then(|p| {
                    p.children()
                        .iter()
                        .filter_map(|&id| dom.get_by_ref(id))
                        .find(|n| n.class == "Humanoid")
                });
            let speed = humanoid
                .map_or(16., |h| number(h, "WalkSpeed", 16.))
                .clamp(0., 1000.);
            v.x = x * speed;
            v.z = z * speed;
            if input.jump && self.grounded {
                v.y = humanoid
                    .map_or(50., |h| number(h, "JumpPower", 50.))
                    .clamp(0., 1000.);
            }
            body.set_linvel(v, true);
        }
        let params = IntegrationParameters {
            dt: DT,
            max_ccd_substeps: 2,
            ..IntegrationParameters::default()
        };
        self.pipeline.step(
            &vector![0., -gravity, 0.],
            &params,
            &mut self.islands,
            &mut self.broad,
            &mut self.narrow,
            &mut self.bodies,
            &mut self.colliders,
            &mut self.impulse,
            &mut self.multibody,
            &mut self.ccd,
            None,
            &(),
            &(),
        );

        let mut current = Contacts::default();
        self.grounded = false;
        for pair in self
            .narrow
            .contact_pairs()
            .filter(|p| p.has_any_active_contact)
        {
            let (Some(&a), Some(&b)) =
                (self.ids.get(&pair.collider1), self.ids.get(&pair.collider2))
            else {
                continue;
            };
            if Some(a) == player || Some(b) == player {
                self.grounded |= pair.manifolds.iter().any(|m| {
                    if Some(a) == player {
                        m.data.normal.y < -0.5
                    } else {
                        m.data.normal.y > 0.5
                    }
                });
            }
            current.insert((a, b));
        }
        for (a, b, active) in self.narrow.intersection_pairs() {
            if active && let (Some(&a), Some(&b)) = (self.ids.get(&a), self.ids.get(&b)) {
                current.insert((a, b));
            }
        }
        let mut events = Vec::new();
        for &(a, b) in current.symmetric_difference(&self.contacts) {
            if [a, b].iter().all(|id| {
                dom.get_by_ref(*id)
                    .is_some_and(|n| bool_prop(n, "CanTouch", true))
            }) {
                events.push((a, b, current.contains(&(a, b))));
            }
        }
        self.contacts = current;
        for (id, link) in &mut self.links {
            if link.shape.fixed {
                continue;
            }
            let n = dom.get_by_ref_mut(*id).unwrap();
            let rb = &self.bodies[link.handle];
            let v = rb.linvel();
            link.frame = frame(rb.position());
            link.velocity = Vector3::new(v.x, v.y, v.z);
            n.properties
                .insert(ustr("CFrame"), Variant::CFrame(link.frame));
            n.properties
                .insert(ustr("Velocity"), Variant::Vector3(link.velocity));
        }
        Ok(events)
    }
}
