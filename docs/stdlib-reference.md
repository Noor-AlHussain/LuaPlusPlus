# Standard library reference

Every `.lpp` file in `src/libraries/` is a self-contained module — none
of them use `import`, so you use them by copying/vendoring the file(s)
you need into your own project (a proper package manager is on the
roadmap; see `CHANGELOG.md`). Each file also carries its own embedded
test suite at the bottom, runnable directly: `lua++ src/libraries/utils/timer.lpp`.

This reference lists every class each file defines. For exact method
signatures, read the source — it's short, consistently formatted
Lua++, and every public method is meant to be self-explanatory from
its name and a glance at the body. Where a namespace has a genuinely
central "start here" class or utility, it's called out explicitly.

> **Status:** 28 of the 37 files below currently run to completion
> without a runtime error through `transpiler2` + LuaJIT — but only 7
> of those 37 (`particle.lpp`, `ui_framework.lpp`, `input.lpp`,
> `ecs.lpp`, `gameloop.lpp`, `scene.lpp`, `tween.lpp`) contain real
> `assert()`-based self-checks that verify their own logic. For the
> rest, "runs without crashing" is a much weaker guarantee than
> "correct" — for example, `utils/string.lpp` was in the passing set
> despite `split()` and `titleCase()` both being completely broken
> (dot-call instead of colon-call on the runtime `ArrayList`), simply
> because the file had no test that exercised those two functions.
> That specific bug is now fixed; others like it likely remain
> undiscovered elsewhere. Run
> `./tests/integration/run_libraries.sh build/lua++` to see current
> crash/no-crash status for every file, and treat any example in this
> document as more trustworthy than the stdlib source it's not
> pointing at — every example below has been run against the real
> compiler while writing this document.

---

## `ai/` — pathfinding, behavior trees, state machines, utility AI, perception

| File | Lines | Classes |
|---|---|---|
| `behavior_tree.lpp` | 1717 | `Blackboard`, `BehaviorNode`, `Selector`, `Sequence`, `Parallel`, `LeafNode`, `ConditionNode`, `Inverter`, `Repeater`, `Timeout`, `AlwaysSucceed`, `AlwaysFail`, `Cooldown`, `BehaviorTree`, plus ready-made behaviors: `PatrolBehavior`, `ChaseBehavior`, `AttackBehavior`, `FleeBehavior`, `WanderBehavior`, `IdleBehavior`, `GuardBehavior`, `SearchBehavior` |
| `pathfinding.lpp` | 418 | `GridNode`, `NavGrid`, `AStar`, `FlowField` |
| `perception.lpp` | 523 | `VisionSensor`, `HearingSensor`, `PerceptionMemory`, `AlertnessTracker`, `PerceptionSystem` |
| `statemachine.lpp` | 632 | `State`, `FSM`, a second lightweight behavior-tree variant (`BTResult`, `BTNode`, `BTSequence`, `BTSelector`, `BTParallel`, `BTInvert`, `BTRepeat`, `BTAction`, `BTCondition`), `Blackboard`, `BehaviorTree`, `Steering`, `NPC` |
| `utility_ai.lpp` | 466 | `Curve`, `Consideration`, `UtilityAction`, `UtilityAI` |

Start with `FSM` (statemachine.lpp) for simple state logic, or
`BehaviorTree` + `Selector`/`Sequence` (behavior_tree.lpp) for
composable AI behaviors. `AStar` (pathfinding.lpp) operates on a
`NavGrid` and returns a path as a list of grid cells.

`utility_ai.lpp`'s `UtilityAI` is a third alternative to FSMs and
behavior trees: instead of authoring explicit transitions or a fixed
priority tree, each candidate `UtilityAction` scores itself against
the current world state via one or more `Consideration`s (a getter +
a response `Curve`), and the reasoner picks whichever action scores
highest — the same pattern used by e.g. The Sims' and RimWorld's AI.
Built-in cooldowns keep an action from firing every single tick, and a
tunable hysteresis bonus keeps near-tied scores from flip-flopping
between actions every frame:

```lpp
var brain = UtilityAI(0.15)  -- 15% bonus for staying on the current action
brain:addAction(
    UtilityAction("flee", 1.0, 2.0):addConsideration(  -- 2s cooldown
        Consideration("dangerHigh", func(ctx) return ctx.danger end, Curve.linear, 0.0, 1.0)))
brain:addAction(
    UtilityAction("rest", 0.6):addConsideration(
        Consideration("safe", func(ctx) return ctx.danger end, Curve.inverse, 0.0, 1.0)))

var chosen = brain:evaluate({danger = 0.8})
PRINT chosen.name   --> "flee"
```

`perception.lpp` is what actually feeds an FSM/behavior-tree/utility-AI
brain the "can I see/hear the player right now" facts those systems
reason over. `VisionSensor` checks range + a field-of-view cone
(comparing the *cosine* of the angle to the target against
`cos(halfFov)`, rather than computing angles directly — both faster
and sidesteps needing `atan2`/`acos`, neither of which is on this
project's available math surface); `HearingSensor` checks range +
distance-attenuated loudness; `PerceptionMemory` tracks each target's
last-known position with automatic decay after not being re-perceived
for a while; and `AlertnessTracker` is a continuous 0..1 meter (fast
rise while perceiving, slower fall while not — the classic stealth-game
shape) with named `"unaware"`/`"suspicious"`/`"alert"` states.
`PerceptionSystem` ties all four together for one NPC:

```lpp
var watcher = PerceptionSystem(
    VisionSensor(12.0, 1.2, 0.0),   -- range, FOV radians, facing angle
    HearingSensor(18.0, 1.0),
    PerceptionMemory(6.0),           -- forget a target 6s after losing it
    AlertnessTracker(0.3, 0.8, 0.6, 0.2))

var targets = Array({id = "player", x = playerX, y = playerY, loudness = footstepLoudness})
watcher:update(dt, npcX, npcY, npcFacingAngle, targets, gameTime, nil)
PRINT watcher:getAlertState()   --> "unaware" | "suspicious" | "alert"
```

## `audio/` — sound effects, spatial audio, DSP


| File | Lines | Classes |
|---|---|---|
| `dsp.lpp` | 676 | `ADSREnvelope`, `LFO`, `Oscillator`, `OnePoleFilter`, `DelayLine`, `SimpleCompressor`, `EnvelopeFollower` |
| `sfx.lpp` | 539 | `Sound`, `SoundInstance`, `SFXManager`, `MusicTrack`, `MusicManager`, `AudioMixer` |
| `spatial.lpp` | 243 | `AudioListener`, `AudioSource`, `SpatialAudio` |

`SFXManager` and `MusicManager` are the entry points for one-shot and
looping audio respectively; `SpatialAudio` combines an `AudioListener`
and `AudioSource`(s) to compute distance-based volume/panning.

`dsp.lpp` fills the signal-processing gap neither of those covers:
`ADSREnvelope` for attack/decay/sustain/release amplitude shaping
(releasing early correctly ramps down from wherever the envelope
actually was, not always from the sustain level); `LFO` for
control-rate parameter modulation and `Oscillator` for audio-rate
waveform generation (sine/square/triangle/saw), including rendering a
whole buffer at once via `:renderBuffer()`; `OnePoleFilter` for
low-pass/high-pass filtering; `DelayLine` for an echo effect with
feedback; `SimpleCompressor` for threshold/ratio dynamic range
compression; and `EnvelopeFollower` for tracking an input signal's
amplitude (fast attack, slower release, the standard shape) — useful
for sidechain ducking or audio-reactive visuals. Everything operates
on plain numbers in the conventional -1..1 sample range, so it plugs
into whatever actual audio output a game's engine layer provides:

```lpp
var env = ADSREnvelope(0.05, 0.1, 0.7, 0.3)
env:trigger()
env:update(0.016)            -- call once per frame/audio block
PRINT env:getValue()          -- current envelope amplitude, 0..1

var osc = Oscillator("saw", 220.0)
var buffer = osc:renderBuffer(512, 44100.0)  -- Array of 512 samples

var delay = DelayLine(11025, 0.4, 0.35)  -- 0.25s echo at 44.1kHz
var wet = delay:process(inputSample)
```

## `graphics/` — rendering, sprites, particles, UI, animation

| File | Lines | Classes |
|---|---|---|
| `animation.lpp` | 1447 | `AnimFrame`, `SpriteAnimation`, `AnimTransition`, `AnimState`, `AnimationController`, `BlendNode`, `Keyframe`, `AnimTrack`, `Timeline`, `AnimationPlayer`, `AnimationCache` |
| `camera.lpp` | 1220 | `Camera2D`, `ScreenShake`, `Viewport2D`, `CameraController`, `CameraStack`, `CameraPath`, `CameraZone`, `CameraRig` |
| `palette.lpp` | 474 | `PColor`, `GradientStop`, `Gradient`, `Palette`, `ColorRampStep`, `ColorRamp` |
| `particle.lpp` | 391 | `Color4`, `Particle`, `ParticlePool`, `EmitterConfig`, `Emitter`, `ParticlePresets`, `ParticleSystem` |
| `renderer.lpp` | 442 | `BlendMode`, `Texture`, `TextureRegion`, `DrawCommand`, `SpriteBatch`, `Camera2D` |
| `sprite.lpp` | 743 | `Sprite`, `AnimFrame`, `AnimClip`, `Animator`, `Tile`, `TileLayer`, `Tilemap`, `VisualParticle`, `ParticleEmitter` |
| `ui.lpp` | 493 | `Anchor`, `Widget`, `Label`, `Button`, `ProgressBar`, `Panel`, `HUD` |
| `ui_framework.lpp` | 535 | `UIStyle`, `Layout`, `Widget`, `Label`, `Button`, `Panel`, `Slider`, `Checkbox`, `ProgressBar`, `TextInput`, `ListView`, `UIManager` |

Note `Camera2D` is defined in both `camera.lpp` (the fuller version,
with shake/paths/zones) and `renderer.lpp` (a lighter version) — pick
one, don't load both files together. Likewise `ui.lpp` and
`ui_framework.lpp` overlap; `ui_framework.lpp` is the more complete,
later-generation version (styling, layout, more widgets).

`palette.lpp` is a small, self-contained color type (`PColor` — its
own RGBA-float color, deliberately independent of `particle.lpp`'s
`Color4`) plus three ways to work with color collections:
`Gradient` for continuous multi-stop interpolation (`:sample(t)`,
stops auto-sort regardless of insertion order), `Palette` for a named
swatch set (a game's UI theme, a character's outfit colors), and
`ColorRamp` for threshold-BUCKETED (not blended) selection — a health
bar that hard-switches to red below 25% rather than smoothly fading:

```lpp
var healthRamp = ColorRamp(PColor.fromHex("#000000"))
healthRamp:addStep(0.0, PColor.fromHex("#ff0000"))
healthRamp:addStep(0.25, PColor.fromHex("#ffff00"))
healthRamp:addStep(0.5, PColor.fromHex("#00ff00"))
PRINT healthRamp:sample(0.6):toHex()   --> "#00ff00"

var sunset = Gradient.fromColors(Array(
    PColor.fromHex("#1e3c72"), PColor.fromHex("#ff7e5f"), PColor.fromHex("#feb47b")))
PRINT sunset:sample(0.5):toHex()  -- smoothly blended midpoint color
```

## `input/` — keyboard, mouse, gamepad, touch

| File | Lines | Classes |
|---|---|---|
| `input.lpp` | 379 | `KeyCode`, `InputState`, `ActionBinding`, `Cursor`, `InputBuffer`, `VirtualAxis`, `InputManager` |
| `keyboard.lpp` | 452 | `KeyCode`, `KeyState`, `Keyboard`, `InputMap` |
| `mouse.lpp` | 336 | `MouseButton`, `Mouse`, `GamepadButton`, `Gamepad`, `TouchPoint`, `Touch` |

`InputManager` (input.lpp) is the highest-level entry point — it wraps
action bindings so you query `"jump"` rather than a raw key code.
`keyboard.lpp`/`mouse.lpp` are lower-level, direct-device-state APIs.

## `math/` — vector, matrix, quaternion, and random/noise math

| File | Lines | Classes |
|---|---|---|
| `vector.lpp` | 1754 | `Vec2`, `Vec3`, `Vec4`, `Mat2`, `Mat3`, `Transform2D`, `Rect`, `Color`, `Range`, `Curve` |
| `matrix4.lpp` | 443 | `Mat4` |
| `random.lpp` | 507 | `Random`, `NoiseGen` |
| `quaternion.lpp` | 436 | `Quaternion` |

```lpp
var a = Vec2(3, 4)
PRINT a:length()        --> 5
var b = a:add(Vec2(1, 1))
PRINT f"{b.x}, {b.y}"   --> 4, 5
```

`utils/math.lpp` (below) also defines `Vec2`/`Vec3`/`Color` — the two
files evolved somewhat independently; `math/vector.lpp` is the more
complete vector-math library, `utils/math.lpp`'s `MathUtils` class is
the one with general-purpose scalar helpers (`clamp`, `lerp`, etc).

`random.lpp`'s `Random` is a seedable xorshift32 stream — unlike the
built-in `math.random()`, two `Random` instances constructed with the
same seed always produce the same sequence, which is what replays,
deterministic procedural generation, and lockstep netcode all need.
It also bundles the derived operations games reach for most:
`range`, `chance`, `choice`, `shuffle`, `weightedChoice`, `gaussian`,
`insideUnitCircle`/`onUnitCircle`. `NoiseGen` is seeded 1D/2D/fractal
*value* noise (smoothed lattice noise, not gradient/Perlin) for
terrain heightmaps, scatter density, and similar visual-only uses.

```lpp
var rng = Random(1337)          -- same seed -> same sequence, always
PRINT rng:nextInt(1, 6)         -- a d6 roll
var loot = rng:choice(Array("common", "rare", "epic"))

var noise = NoiseGen(42)
PRINT noise:fractal2D(x * 0.05, y * 0.05, 4, 0.5)  -- terrain height sample
```

`quaternion.lpp`'s `Quaternion` covers 3D rotation: construction from
an axis+angle or Euler angles, Hamilton product, conjugate/inverse,
vector rotation, and both `nlerp` (cheap, real-time) and true `slerp`
interpolation. It's deliberately self-contained (plain `{x=,y=,z=}`
tables instead of importing `Vec3` from `vector.lpp`, matching this
stdlib's convention of every file being independently runnable) and
ships its own fast acos/asin polynomial approximations, since neither
is in the available math surface.

```lpp
var q = Quaternion.fromAxisAngle({x=0, y=1, z=0}, 1.5708)  -- 90° about Y
var rotated = q:rotateVector({x=1, y=0, z=0})              -- ~(0, 0, -1)
var blended = qStart:slerp(qEnd, 0.5)                       -- halfway rotation
```

`matrix4.lpp`'s `Mat4` is the 3D transform/projection counterpart to
`vector.lpp`'s 2D-focused `Mat2`/`Mat3` — construction from
translation/scaling/rotation/a quaternion (accepts any table with
x/y/z/w fields, so `quaternion.lpp`'s `Quaternion` instances work
directly without a cross-file dependency), plus `perspective()`/
`orthographic()` projection matrices and a right-handed `lookAt()`
view matrix. Row-major storage, points transformed as column vectors
(`v' = M * v`), so composing transforms via repeated `:multiply()`
calls follows normal matrix-algebra rules — `T:multiply(R):multiply(S)`
applied to a point scales first, then rotates, then translates:

```lpp
var model = Mat4.translation(0, 5, 0):multiply(Mat4.rotationY(0.5))
var view = Mat4.lookAt({x=0,y=0,z=10}, {x=0,y=0,z=0}, {x=0,y=1,z=0})
var proj = Mat4.perspective(1.0472, 16.0/9.0, 0.1, 1000.0)  -- 60° vertical FOV
var worldPos = model:transformPoint(1, 0, 0)
```

## `networking/` — TCP/UDP/WebSocket, state sync, RPC

| File | Lines | Classes |
|---|---|---|
| `rpc.lpp` | 372 | `RPCRegistry`, `RPCEndpoint` |
| `sync.lpp` | 502 | `NetEntity`, `Snapshot`, `SnapshotBuffer`, `PlayerSlot`, `Lobby`, `SyncManager` |
| `tcp.lpp` | 482 | `Packet`, `SocketState`, `TCPConnection`, `TCPServer`, `UDPSocket`, `WebSocket` |

`SyncManager` (sync.lpp) is a snapshot-based state-sync layer built on
top of the lower-level socket primitives in `tcp.lpp`.

`rpc.lpp`'s `RPCEndpoint` is a request/response/notify RPC layer:
register handlers on an `RPCRegistry`, `:connect()` two endpoints, and
`:request(method, args, onResult, onError)` to call the other side.
The transport is an explicit two-step inbox/outbox model rather than
real sockets (deliberately, so the request/response/notify contract —
method dispatch, id-matching, error propagation — is fully
unit-testable without any actual network I/O): calling `:request()`
queues a message on the peer, and nothing happens until the peer calls
`:processInbox()` (executing the handler and queuing a response back),
and nothing happens with the *result* until the original caller in
turn calls its own `:processInbox()`. The same message shapes carry
directly onto a real transport (a `Packet` over `tcp.lpp`'s
`TCPConnection`, a WebSocket frame, etc) — only `:_deliver()`'s
destination needs to change:

```lpp
var registry = RPCRegistry()
registry:register("addGold", func(args) return {newTotal = args.have + args.amount} end)

var client = RPCEndpoint()
var server = RPCEndpoint(registry)
client:connect(server)

client:request("addGold", {have = 100, amount = 25},
    func(r) PRINT r.newTotal end,   -- onResult
    func(e) PRINT "error: " .. e end) -- onError

server:processInbox()  -- server executes the handler, queues a response
client:processInbox()  -- client receives it, fires onResult -> prints 125
```

## `physics/` — 2D collision, rigid bodies, gravity, world simulation, soft bodies

| File | Lines | Classes |
|---|---|---|
| `collision.lpp` | 469 | `Contact`, `CollisionDetector`, `RayHit`, `Raycast`, `Trigger`, `SpatialHash` |
| `collision2d.lpp` | 1181 | `Manifold`, `RayHit`, `AABB`, `Circle2D`, `OBB2D`, `Ray2D`, `Collision2D`, `CollisionGrid`, `SpatialList` |
| `gravity.lpp` | 498 | `GravityField`, `Spring`, `DragForce`, `Buoyancy`, `WindForce`, `Explosion`, `DistanceConstraint`, `HingeJoint` |
| `rigidbody.lpp` | 449 | `PhysicsMaterial`, `RigidBody`, `Shape`, `CircleShape`, `BoxShape`, `CapsuleShape` |
| `softbody.lpp` | 584 | `VPoint`, `DistanceLink`, `VerletBody`, `Rope`, `Cloth` |
| `world.lpp` | 386 | `CollisionPair`, `PhysicsWorld` |

`PhysicsWorld` (world.lpp) is the top-level simulation step; it
composes `RigidBody` (rigidbody.lpp) instances using shapes from
`collision2d.lpp` and forces from `gravity.lpp`.

`softbody.lpp` uses Verlet integration (position-based, rather than
`rigidbody.lpp`'s explicit velocity/force approach) — the standard
technique for rope/cloth/deformables, since it makes distance
constraints trivial to satisfy iteratively and stays stable even with
many connected points and a coarse timestep. `VerletBody` is the
general point+link system (`Rope`/`Cloth` are convenience builders on
top of it); links support optional tearing past a stretch threshold,
and a pinned point's mass is effectively infinite — constraint
correction goes entirely to the other end:

```lpp
var rope = Rope.create(0, 0, 100, 0, 10, true, false)  -- pinned at the start
FOR i = 1, 60 DO
    rope:simulate(0.016, 0, 500)  -- dt, gravityX, gravityY
END
var points = rope:getPositions()  -- Array of {x=, y=} for rendering as a line strip

var cloth = Cloth.create(0, 0, 12, 8, 15.0, true, true)  -- pinned top row, with shear links
cloth:simulate(0.016, 0, 500)
```

## `scene/` — ECS, game loop, scene graph, tweening, inventory, dialogue

| File | Lines | Classes |
|---|---|---|
| `dialogue.lpp` | 422 | `DialogueChoice`, `DialogueNode`, `DialogueTree`, `DialogueRunner` |
| `ecs.lpp` | 1176 | `ComponentRegistry`, `ComponentStore`, `Entity`, `System`, `Query`, `EventBus`, `World`, plus example systems: `MovementSystem`, `AccelerationSystem`, `HealthSystem`, `LifetimeSystem`, `ScriptSystem` |
| `gameloop.lpp` | 1090 | `FrameStats`, `Accumulator`, `GameTimer`, `AssetRecord`, `AssetLoader` (+ `TextureLoader`/`SoundLoader`/`FontLoader`/`DataLoader`), `AssetManager`, `GameLoop`, `SceneManager`, `EventBusGL`, `Scene` |
| `inventory.lpp` | 610 | `Item`, `ItemStack`, `Inventory`, `Equipment`, `CraftingRecipe` |
| `quest.lpp` | 527 | `QuestObjective`, `Quest`, `QuestManager`, `Achievement`, `AchievementManager` |
| `scene.lpp` | 1157 | `EventBus`, `Transform`, `SceneNode`, `Camera2D`, `Layer`, `SceneTransition`, `Scene`, `SceneManager` |
| `tween.lpp` | 962 | `Easing`, `Tween`, `TweenChain`, `TweenGroup`, `TweenManager` |

`World` (ecs.lpp) is a full entity-component-system: define
`Component`s, register `System`s that `Query` for entities with a
given component set, and call `World:update(dt)` each frame.
`GameLoop` (gameloop.lpp) is a fixed-timestep loop with an
`Accumulator` for deterministic physics ticks. Note `Scene` and
`SceneManager` also each appear in both `gameloop.lpp` and
`scene.lpp` — again, pick one file per concept rather than loading
both.

`inventory.lpp` covers item/inventory/crafting logic: `Inventory` is a
fixed-capacity slot array with auto-stacking `addItem`/`removeItem`
(new stacks only get created once existing ones of the same item are
full, and a stack's slot clears itself once its count hits zero).
`Equipment` is a set of named, category-checked equip slots (equipping
into a slot returns whatever was equipped there before, so the caller
can put it back in their `Inventory`). `CraftingRecipe` checks/applies
an ingredient list against an `Inventory` — crafting either fully
succeeds or has zero effect, it never partially consumes ingredients
on failure:

```lpp
var inv = Inventory(20)
inv:addItem(Item("ore", "Iron Ore", "material", 99, 2, 1.0), 5)

var recipe = CraftingRecipe("Smelt Ingot", ingotItem, 1):addIngredient("ore", 3)
if recipe:canCraft(inv) then
    recipe:craft(inv)   -- consumes 3 ore, adds 1 ingot
end
```

`dialogue.lpp` covers branching conversations: a `DialogueTree` is a
graph of `DialogueNode`s (speaker + `{placeholder}`-interpolated text)
connected either linearly (`:setAutoAdvance(nextId)`) or via
`DialogueChoice`s, each optionally gated by a `condition(context)`
function and/or carrying an `onSelect(context)` side effect (setting a
quest flag, for instance). A `DialogueRunner` walks the tree against a
mutable `context` table, tracking full visit `history`:

```lpp
var tree = DialogueTree("greet")
var greet = DialogueNode("greet", "Guard", "Halt, {playerName}!")
greet:setAutoAdvance("question")
tree:addNode(greet)

var question = DialogueNode("question", "Guard", "State your business.")
question:addChoice(DialogueChoice("I have the key.", "letIn",
    func(ctx) return ctx.hasKey end,
    func(ctx) ctx.usedKey = true end))
tree:addNode(question)

var runner = DialogueRunner(tree, {playerName = "Kael", hasKey = true})
runner:start()
PRINT runner:getDisplayText()   --> "Halt, Kael!"
runner:advance()                 -- follows the linear auto-advance
runner:choose(1)                 -- picks the (only) available choice
```

`quest.lpp` covers quest tracking and achievements as two related but
independently-usable systems. A `Quest` is one or more `QuestObjective`s
(each a simple count toward a target) gated by prerequisite quest ids;
`QuestManager:canStart()` checks every prerequisite is in its
completed set before allowing `:startQuest()`, and
`:updateObjective(questId, objectiveId, amount)` auto-completes the
quest (firing `onComplete` exactly once) once every objective is done
— completing a quest immediately unlocks anything that lists it as a
prerequisite. `Achievement` is deliberately simpler (no prerequisites,
no multi-objective composition): just accumulate progress toward a
target via `AchievementManager:addProgress(id, amount)` until it
unlocks, firing `onUnlock` exactly once:

```lpp
var mgr = QuestManager()
var q = Quest("slay_wolves", "Wolf Trouble", "The village needs help.")
q:addObjective(QuestObjective("kill", "Kill 5 wolves", 5))
q:setOnComplete(func(quest) PRINT "Quest complete: " .. quest.name end)
mgr:registerQuest(q)
mgr:startQuest("slay_wolves")
mgr:updateObjective("slay_wolves", "kill", 5)  -- fires onComplete
```

## `tools/` — profiling, logging, hot reload, debugging, dev console

| File | Lines | Classes |
|---|---|---|
| `console.lpp` | 477 | `ConsoleCommand`, `CVar`, `Console` |
| `profiler.lpp` | 771 | `PerfSample`, `Profiler`, `LogLevel`, `LogEntry`, `Logger`, `WatchedFile`, `HotReload`, `AssetType`, `Asset`, `AssetLoader`, `Inspector`, `DebugDraw` |

A grab-bag of in-engine developer tools: `Profiler` for frame timing,
`Logger` for leveled logging, `HotReload` for watching files and
reloading on change, `Inspector`/`DebugDraw` for visual debugging.

`console.lpp`'s `Console` is an in-game dev console: register
`ConsoleCommand`s (name + handler + minimum arg count) and typed
`CVar`s (int/float/bool/string dev variables settable at runtime —
`"god_mode 1"` style), plus alias expansion, input history
(`:historyPrevious()`/`:historyNext()` for up/down-arrow browsing),
prefix-based `:suggest()` for tab-completion, and a capped output log.
Its tokenizer understands double-quoted arguments with embedded
spaces (`say "hello there"` is 2 tokens, not 3):

```lpp
var console = Console()
console:registerCommand("give", func(args, c)
    return "gave " .. args:get(2) .. "x " .. args:get(1)
end, "give <item> <count>", 2)
console:registerCVar("god_mode", "bool", false, "invincibility toggle")

console:execute("give sword 1")   --> "gave 1x sword"
console:execute("god_mode 1")     --> "god_mode set to true"
```

## `utils/` — the general-purpose toolbox

| File | Lines | Classes |
|---|---|---|
| `array.lpp` | 390 | `ArrayList`, `ObjectPool` |
| `data_structures.lpp` | 1526 | `Stack`, `Queue`, `Deque`, `PriorityQueue`, `LinkedNode`, `LinkedList`, `Grid2D`, `RingBuffer`, `OrderedMap`, `Bag`, `BitSet` |
| `event_system.lpp` | 1201 | `EventHandler`, `EventEmitter`, `EventQueue`, `EventBucket`, `EventFilter`, `Signal`, `SignalBus`, `EventLogger`, `TypedEventBus` |
| `file.lpp` | 69 | `FileSystem` |
| `json.lpp` | 28 | `JSON` |
| `localization.lpp` | 395 | `LocaleData`, `Localization` |
| `math.lpp` | 784 | `Vec2`, `Vec3`, `Color`, `Rect`, `Range`, `MathUtils`, `Easing` |
| `pool.lpp` | 1150 | `ObjectPool`, `PoolManager`, `SparseSet`, `FreeList`, `ReuseQueue`, `ComponentPool`, `MemoryStats` |
| `save.lpp` | 527 | `SaveData`, `SaveManager` |
| `string.lpp` | 195 | `StringUtils` |
| `timer.lpp` | 388 | `Timer`, `Stopwatch`, `Tween`, `Scheduler` |
| `validation.lpp` | 432 | `SchemaField`, `Schema`, `Validator` |

The `ArrayList` runtime type (also built into `transpiler2`'s output
preamble automatically, so it's always available with no file to
include) lives conceptually here — `array.lpp`'s version is the
source-of-truth `.lpp` implementation. `JSON.stringify(val)` /
`JSON.parse(s)` are the two entry points for `json.lpp`.

`localization.lpp`'s `Localization` handles translated text: register
a `LocaleData` per language, switch the active locale at runtime, and
`:get(key, params)` resolves + `{placeholder}`-interpolates a string,
falling back to a designated fallback locale (and finally a visible
`[[missing:key]]` marker) if a key isn't defined for the active
locale. `:getPlural(key, count, params)` picks between registered
plural forms (`{one=..., other=...}` by default, or any custom
category set via a locale's own `pluralRule` function for languages
needing more than a simple singular/plural split):

```lpp
var en = LocaleData("en")
en:set("welcome", "Welcome, {name}!")
en:setPlural("apples", {one = "{count} apple", other = "{count} apples"})

var loc = Localization("en")
loc:registerLocale(en)
PRINT loc:get("welcome", {name = "Sam"})     --> "Welcome, Sam!"
PRINT loc:getPlural("apples", 3)              --> "3 apples"
```

`save.lpp`'s `SaveManager` handles versioned save-game slots with
tamper/corruption detection (an embedded checksum) and a migration
system for upgrading old saves forward one version step at a time.
It's storage-backend agnostic — `:save()`/`:load()` work against
in-memory slots, and `:exportSlot()`/`:importSlot()` hand off the raw
checksummed string to whatever you actually persist with (disk via
`file.lpp`, a socket via `networking/tcp.lpp`, etc). The wire format
is a simple length-prefixed encoding rather than JSON, specifically so
string values never need escaping (quotes, colons, and newlines all
pass through untouched):

```lpp
var mgr = SaveManager(2)  -- current save-schema version = 2
mgr:registerMigration(1, 2, func(data)
    data:setString("class", data:getString("class", "warrior"))
end)

var data = SaveData(2)
data:setInt("level", 12)
data:setFloat("hp", 87.5)
mgr:save("slot1", data)

var loaded = mgr:load("slot1")   -- nil if corrupted/tampered/missing
PRINT loaded:getInt("level")     --> 12
```

`StringUtils` (string.lpp) is a static-method utility class:

```lpp
PRINT StringUtils.trim("  hi  ")            --> hi
PRINT StringUtils.startsWith("hello", "he") --> true

var parts = StringUtils.split("a,b,c", ",")  -- returns an ArrayList
parts:forEach(func(v) PRINT v end)           --> a  b  c
```

`MathUtils` (math.lpp) similarly:

```lpp
PRINT MathUtils.clamp(15, 0, 10)   --> 10
PRINT MathUtils.lerp(0, 100, 0.5)  --> 50
```

`FileSystem` (file.lpp) wraps basic file I/O — **but note the core
operations (`read`, `write`, `append`, `exists`, `delete`) are
currently stubs** (they return `nil`/`false` unconditionally, with an
explicit `-- implemented via FFI in runtime` comment in the source).
Of the path-manipulation helpers, only `joinPath` is currently
functional; `getExtension`, `getFileName`, and `getDirectory` call an
`.last()` method that doesn't exist on the runtime `ArrayList` type
(or use dot-call syntax where colon-call is required) and will raise
a runtime error:

```lpp
PRINT FileSystem.joinPath("save", "game1.json")  --> save/game1.json
```

(`joinPath` depends on `StringUtils.endsWith`, so load `string.lpp`
alongside `file.lpp`.)

Wiring the I/O stubs up to real file access (via LuaJIT's FFI) and
fixing the broken path helpers are both tracked on the roadmap.

`validation.lpp`'s `Schema` validates a plain data table field by
field — useful for checking save data before trusting it, a network
payload before acting on it, or plain user input. `:field(name)`
returns a `SchemaField` for fluent chaining
(`:ofType()`/`:range()`/`:length()`/`:oneOf()`/`:custom()`/
`:optional()`), and `:validate(data)` collects EVERY failing field's
errors in one pass rather than stopping at the first, which is what a
form or config-file validator actually wants. It's deliberately not a
full JSON-Schema clone — no nested sub-schemas, no regex (this
project's string surface has none) — just the field-level rules that
cover most real validation needs, plus `Validator`'s reusable
predicate helpers for use inside `:custom()`:

```lpp
var schema = Schema("player")
schema:field("name"):ofType("string"):length(1, 20)
schema:field("level"):ofType("number"):range(1, 99)
schema:field("email"):optional():custom(Validator.looksLikeEmail)

var result = schema:validate({name = "Kael", level = 150})
PRINT result.valid           --> false
PRINT result.errors:len()    --> 1 ("level" exceeds its range)
```

---

## Runtime built-ins (no file needed)

A handful of things are available in every Lua++ program without
including any stdlib file — they're baked into `transpiler2`'s
generated Lua preamble:

- **`ArrayList()`** — growable list: `push`, `pop`, `get`, `set`,
  `clear`, `sum`, `forEach`, `map`, `filter`, `indexOf`, `remove`,
  plus a `.size` field.
- **`Array(...)`** — fixed-size array literal helper.
- Event helpers (`on`/`once`/`emit`/`off`) used by the `event_system.lpp`
  classes above are also present at the runtime level.

Everything else — physics, rendering, pathfinding, and so on — is
ordinary `.lpp` source you bring into your project as needed.
