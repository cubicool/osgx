# `osgx` core — everything not under its own namespace

Reference for the always-available, non-namespaced parts of `osgx.hpp` — the classes and helpers
that live directly in `osgx::`, one section per header. For the opt-in, explicitly-`#include`d
subsystems (each with its own C++ namespace), see [DEBUG.md](DEBUG.md), [IMGUI.md](IMGUI.md),
[PLATFORM.md](PLATFORM.md), and [GLTF.md](GLTF.md) instead.

> [!NOTE]
> Most types below are built via a static `Type::create(...)` rather than `osgx::make_ref<Type>(...)`.
> `make_ref` is for a plain constructor call; `create()` is for a factory that assembles several
> real OSG objects — a camera, its FBO attachments, a depth-only `Program`, an SSBO and its
> uniforms — and hands back the finished bundle as one struct, work no single constructor could do.
> Every osgx-owned factory converges on this one call shape (`create()`, or a distinctly-named verb
> like `::load()`/`::prepare()` only when the operation genuinely isn't "build one") rather than a
> taxonomy of `create*`/`make*` free
> functions — one predictable shape to remember beats memorizing which verb applies where. A
> function returning a type osgx doesn't own (`osg::Camera`, `osg::TextureCubeMap`, ...) stays a
> free function, since there's no class to hang a static method on.

## `osgx/Core.hpp`

- `OSGX_DISABLE_WARNINGS` / `OSGX_ENABLE_WARNINGS` silence noisy OSG headers with compiler-specific diagnostic push/pop macros (`__clang__` branch first, then `__GNUC__`, then a no-op fallback).
- `ObjectPath` — a `std::list<std::string>` dotted-path accumulator (`.str()` joins with `.`).
- `vec_t` (`osg::Vec3::value_type`) and the `_v`/`_sz`/`_z` literals provide compact OSG scalar and `std::size_t` literals.
- `OSGReferenced`, `OSGArray`, and `OSGDrawElements` are concepts that constrain helpers to the expected OSG base types.
- `make_ref<T>(args...)` / `make_ref<T>(nullptr)` and `make_nref<T>(name, args...)` create `osg::ref_ptr` objects, optionally naming the object immediately.
- `tick` and `call(func, args...)` provide lightweight `osg::Timer`-based timing around arbitrary callables, returning `std::pair<optional<Result>, delta_ticks>`.
- `getFirstParent<T>()` walks an OSG parent chain and returns the first parent matching a requested type.
- `ring_buffer<T, N>` and `aring_buffer<T, N>` keep fixed-size recent samples, with the arithmetic version adding `.average()` (all valid samples) and `.average(count)` (last N). `RING_BUFFER_T(T, N)` exposes protected members in subclasses via `using`.
- `findDataFile()` wraps the `osgDB` file utils, letting you specify multiple paths/suffixes in one call.

## `osgx/Library.hpp`

`osgx::Library` owns libosgx's process-wide state: the shader-lib catalogs (registered by its
constructor), the `cachedShader()`/`cachedProgram()` caches, the `SharedBRDFLUT` textures, and the
`PixelText` atlas. The state is created by the constructor and released by the destructor, so none
of it is left for static destruction at process exit.

```cpp
auto lib = osgx::initialize(arguments); // before the viewer, so the viewer is destroyed first
osgViewer::Viewer viewer(arguments);
```

- Exactly one may be alive; constructing a second throws `std::logic_error`.
- `resolveShaderLibs()`, `registerShaderLibs()`, `cachedShader()`, `cachedProgram()`,
  `SharedBRDFLUT::create()`, and `PixelText` throw `std::logic_error` while no Library is alive.
- Libraries built on osgx subclass it (`class Library: public osgx::Library`), which initializes
  osgx first and releases the subclass's state first. `Library::instance<T>()` returns the live
  Library as `T`.
- Binding slots (`osgx::Bindings`, types `UBO`, `SSBO` and `TextureUnit`, each its own index space): each library declares slot
  names, optionally with a preferred index (osgx's texture-unit slots prefer the units they used as
  fixed constants: Material 0-3, Environment 5-7, SDF 10); a slot gets its index on first use, so
  only features a program uses consume indices. GLSL writes `@<name>@` (e.g.
  `layout(std140, binding = @osgx::environment@)`), which `resolveShaderLibs()` substitutes.
  `LibraryOptions::bindings` pins a slot's index by name; `LibraryOptions::reserve` keeps indices
  free for the application's own buffers (`reserveBelow(type, count)` reserves `[0, count)`, so
  osgx assigns that type from `count` up). Two pins sharing an index, or a pin naming an undeclared
  slot, throw. `Bindings::slots()` lists every declared slot with its index once assigned.
  `examples/osgx-library.cpp` shows all three for an application with its own shaders (a declared
  `app::globals` slot, a reserved hard-coded SSBO 0, a pinned `osgx::material`).
- Python: `lib = osgx.initialize(bindings=..., reserve=...)`, kept referenced until the viewer is
  done; `lib.binding(name)`, `lib.declare(type, name, preferred=None)`, `lib.slots()`. The Python
  module's subclass also owns `osgx.gltf`'s async-reader texture cache.

### Buffer blocks and samplers

A GLSL block goes in a uniform buffer (UBO, `std140`, `Bindings::Type::UBO`) when all three hold:

1. Its size is fixed at shader compile time (no unsized `[]` array).
2. It fits in 16 KB, the minimum `GL_MAX_UNIFORM_BLOCK_SIZE`.
3. The shader only reads it.

Otherwise it goes in a shader storage buffer (SSBO, `std430`, `Bindings::Type::SSBO`).

When a block qualifies for both:

- UBO: every invocation reads the same data (a material, an environment, a light set). GPUs read
  uniform buffers through a constant cache that is fastest when all invocations read the same
  address.
- SSBO: each invocation indexes different elements (per-glyph, per-layer, per-joint data).

Binding points are the other reason to prefer UBOs. OpenGL 4 guarantees at least 36 uniform-buffer
binding points and 12 uniform blocks per shader stage, but only 8 shader-storage-buffer binding
points.

A block built from 16-byte rows (`vec4`s, or a `vec3` followed by a scalar) has the same byte
layout under `std140` and `std430`; `std140` differs by rounding scalar and `vec2` array strides,
and struct alignment, up to 16 bytes.

In osgx: `Material`, `Environment`, `LightSet`, `GridSettings` and `SDF` are UBOs; the glTF joint
palette (`osgx::joints`) and `PixelText`'s glyph indices (`osgx::pixelText`) are SSBOs.

Samplers: a sampler declared in more than one shader object of a Program takes its unit from a
uniform, not `layout(binding)`. NVIDIA's linker rejects identical `layout(binding)` sampler
redeclarations when the objects declare other bound samplers in a different order (valid GLSL;
glslangValidator links it), and ignores a sampler binding declared only in an object that does not
use the sampler. Uniform and storage blocks redeclared across objects link correctly, provided
every declaration carries the same `binding`.

## `osgx/Visitors.hpp`

- `LambdaVisitor<Node>` — `NodeVisitor` wrapping `std::function<void(Node&)>`.
- `IndexedVisitor` — tracks traversal depth in `_i`; use `itraverse()` instead of `traverse()`.
- `NameVisitor` — auto-assigns `$ClassName_N` names to unnamed nodes (`CLASS`/`PATH`/`FORCE` options).
- `DescribeSceneVisitor` — prints the scene tree to stdout, indented by depth; unnamed objects as `ClassName@0x<address>`. Read-only: it never names nodes or sets user values (use `NameVisitor` for generated names).
- `VisitorEventHandler<Visitor, Viewer>` — runs a visitor against the scene root when a key is pressed.
- `LambdaKeyHandler` — wires one or multiple keys to a lambda `(ea, aa[, key]) -> bool`.
- `FilterNotifyHandler` — an `osg::NotifyHandler` that suppresses known-noisy OSG messages by regex (draw()/cull() spam, BufferObject release messages) before writing the rest to stderr.

## `osgx/Array.hpp`

- `Array<BaseArray>` wraps `osg::Vec2Array`/`Vec3Array`/`Vec4Array`/`FloatArray` (aliased directly under those names in `osgx::`) with:
  - Constructors from initializer-list, an input range, variadic args (each convertible to the element type), or — since 2026-08-18 — an element *count* (`explicit Array(std::size_t count)`, preallocates default-constructed elements, matching `BaseArray`'s own sized constructor). For `osgx::FloatArray` specifically, a bare `int`/`unsigned` literal still prefers the variadic single-element constructor over the sized one (exact-match template deduction beats the `int→size_t` conversion) — pass an actual `std::size_t` (e.g. the `_sz` UDL) to select the sized constructor unambiguously there. Non-arithmetic element types (`Vec2/3/4Array`) have no such ambiguity.
  - `append_range()`, `append_n<N>()` (compile-time count), `append_n(value, n)` (runtime count).
  - `span()` / `span(start, count)` — `std::span` views (mutable or const).
  - `view()` / `view(start, count)` — `std::ranges::subrange` views.
  - `static create(...)` factory returning `osg::ref_ptr<Array>`.
  - Fully interchangeable with native `osg::*Array` — same layout, same serialization, `dynamic_cast`/`static_cast` compatible in both directions (see `examples/osgx-array.cpp`).
- `DrawElements<BaseElements>` wraps `osg::DrawElementsU{Byte,Short,Int}` (aliased as `DrawElementsUByte`/`UShort`/`UInt`) with:
  - Constructors from `GLenum mode` + initializer-list / range / variadic.
  - `append()`, `append_range()`, `checked_push()` (bounds-checked, throws on overflow).
  - Static factories: `triangles()`, `lines()`, `strip()`, `fan()`.
  - `span()`, `view()`, `static create(...)`.

## `osgx/Callbacks.hpp`

- `CallbacksGroup<Callback>` — composite callback that fans out to multiple registered callbacks, in list order, side by side (**not** chained via `Callback::setNestedCallback`). Aliased as `CameraDrawCallbacksGroup`, `NodeCallbacksGroup`, `DrawableDrawCallbacksGroup`.
  - `add(cb)`/`remove(cb)` — identity-based.
  - `size()`/`get(i)`/`set(i, cb)`/`removeAt(i)`/`insert(i, cb)` — index-based, added so bindings can expose a real sequence proxy instead of `py::dynamic_attr()`.
- `LambdaCallbackBase<Callback, Fn>` + concrete `CameraDrawLambdaCallback` / `NodeLambdaCallback` — adapt a lambda to the matching OSG callback type.
- `WriteTextureCallback` — a `Camera::DrawCallback` that asynchronously writes a texture to disk on demand (`.write(filename)`, atomic-`bool`-flag triggered).

## `osgx/Picking.hpp`

Texture-based object-ID picking: an RTT camera renders a flat "pick ID" shader (1-based; 0 =
background), encoded as 32-bit RGBA.

- `makePickCamera(w, h, image*)` / `makePickCamera(w, h, Texture2D*)` — assembles the pick camera (shader, `BlendFunc`, small-feature culling disabled, `ABSOLUTE_RF`).
- `decodePickID(px)` — decodes all 4 RGBA bytes into a 32-bit ID.
- `PickRule` (`std::function<uint32_t(const uint8_t*, int)>`) — `spiralPick` (default), `pickCenter`, `pickMostCoverage`, `pickNearestToCenter`.
- `PickReadback` — shared atomic state (`onPick`/`onEnter`/`onLeave`, mouse position, last ID); `PickReadbackSync`/`PickReadbackAsync` are the SYNC (`osg::Image` readback) and ASYNC (`Texture2D` + PBO + `glGetTexImage`) variants, each with `Mode::CLICK`/`Mode::CONTINUOUS`.
- `PickCameraSync` — syncs the pick camera's view/projection from the viewer camera every update traversal (with an optional 1×1 sub-frustum for continuous hover).
- `PickHoverCallback` — polls `lastID()` on the update thread and fires `onEnter`/`onLeave` on transitions; the correct way to trigger scene-graph mutation from a hover event.
- `PickHandler` — routes click/move events to the readback (`continuous=true` for hover, `consumeEvents=true` for exclusive picking).

See `examples/osgx-picking.cpp` (full SYNC/ASYNC × click/continuous matrix) and `examples/osgx-hover.cpp` (`onEnter`/`onLeave` driving real scene mutation).

## `osgx/Manipulators.hpp`

- `MultiCameraManipulator` — composite manipulator routing input to one active `Target` (name, manipulator, optional dedicated camera/scene, optional `setActive` callback); `addTarget()`, `activate(index)`/`next()`, `getActiveIndex()`/`getNumTargets()`, key-toggle via `setToggleKey()` (default `'x'`).
- `Ortho2DManipulator` — orthographic 2D camera manipulator owning both view *and* projection matrices. Pan (drag), geometric zoom (scroll), pixel-nudge zoom (Shift+scroll), optional Ctrl-drag 3D tilt (yaw/pitch tracked as independent angles, pitch clamped to ±89°), automatic near/far. Unrotated plane configurable via `setPlaneNormal()`/`setScreenUp()` (default XY, +Z normal).
- `OrbitAxisManipulator` — a "turntable" manipulator: orbits a fixed vertical guide line through the model's bounds, always looking level, dollying on zoom. Mouse move/drag is always active (no button needed), bounded like a trackpad by the screen edge unless composed with `osgx::CursorCapture` via `orbitByDelta()`/`setLiveOrbitEnabled(false)`. Orientation configurable via `setUpAxis()`/`setHomeDirection()` (default Z-up, from -Y).
- `PlayerManipulator<Base>` — parameterized-base mixin (`Base` constrained to any `osgGA::StandardManipulator`-derived class) sharing "modern game camera" look concerns across every osgx gaming-style manipulator: `LookStyle` (`ALWAYS` — raw mouse look, no button; `CLICK_HOLD` — only while `setLookButton()`'s button is held), `setSensitivity()`, `setInvertY()`, and an internally-owned `osgx::CursorCapture` (hide+warp+accumulate) — unlike `OrbitAxisManipulator`'s own CursorCapture, which stays composed at the application level, this mixin treats capture as the expected default, not an optional bolt-on.
- `FirstPersonManipulator` — `PlayerManipulator<osgGA::FirstPersonManipulator>` leaf adding continuous WASD (`setMoveSpeed()`, units/sec) on top of the stock class's mouse-look, which otherwise has zero keyboard binding of its own.
- `PlayerFollowManipulator` — a from-scratch orbit/follow `osgGA::StandardManipulator`, deliberately NOT built on `osgGA::OrbitManipulator`/`NodeTrackerManipulator` (whose hidden behavior — tracking a node's *bounding-sphere center* rather than its position, silently no-op'd pan, a rotate codepath that branches on `getVerticalAxisFixed()` — osgx doesn't fully control). `setTrackNode()` follows a node's live world-space *translation* instead (read fresh each call via `getParentalNodePaths()`, never a bounding volume, so this also works correctly on an animating/skinned mesh, not just a static one), with the camera's azimuth locked to that node's own facing (yaw only, extracted via `atan2`). Left-drag orbit is a deliberate, understood *port* of `NodeTrackerManipulator`'s own elevation/azimuth rotate formula — same feel, now fully owned code. Scroll-wheel zoom only (`setWheelZoomFactor()`, `setDistanceLimits()`, `setInvertZoom()`) — no pan, never implemented (not merely disabled).
- `ThirdPersonManipulator` — `PlayerManipulator<PlayerFollowManipulator>` leaf; `setTrackNode()` is inherited directly, unchanged in name from before this class was rebuilt onto `PlayerFollowManipulator`. Default look button is LEFT (`PlayerFollowManipulator`'s own — and only — rotate control, unlike `PlayerManipulator<Base>`'s RIGHT default), `LookStyle::CLICK_HOLD` by default (an orbit camera that spins on every raw mouse move with no button held would fight normal zoom use). No WASD — `PlayerFollowManipulator` has no `moveForward()`/`moveRight()` equivalent to add it through; see `PlayerMovementHandler` below for driving the tracked node itself.
- `PlayerMovementHandler` — a plain `GUIEventHandler`, NOT a `CameraManipulator` (it mutates some OTHER node's `osg::MatrixTransform`, which a camera manipulator has no business doing). TANK-style only: W/S translate along the target's own current facing, A/D rotate it in place (no strafe yet); `setMoveSpeed()`/`setTurnSpeed()`. Pairs naturally with `ThirdPersonManipulator`'s azimuth lock — the camera just follows wherever the target turns, no camera-relative math needed.
- `ActionsManipulator<Base=osgGA::TrackballManipulator>` — wraps any `osgGA::CameraManipulator` with `addUpdateCameraCallback(osg::Callback*, runOnce)` / `removeUpdateCameraCallback()`, an async-apply queue (safe to mutate mid-callback-iteration), and `currentTime()` sourced from the FRAME event (not a polled `osg::Timer`) for [`osgx::CameraActions`](#osgxcameraactionshpp) to read.

## `osgx/Viewpoint.hpp`

`Viewpoint` is an `{eye, center, up}` camera pose (`up` defaults to `+Z`): `FlyToCallback`'s
targets, `osgx::gltf::Camera`'s pose, and `CameraManipulator::setHomePosition()`'s arguments.

- `getViewMatrix()` / `fromViewMatrix(view, distance=1)`. A view matrix holds eye and orientation
  but not the distance to `center`, so `fromViewMatrix()` places center `distance` ahead, and
  `up` comes back orthogonal to the view direction.
- `withPivot(pivot)` - same eye, direction and up, with center moved along the view ray to the
  point nearest `pivot`. An orbit-style manipulator orbits `center`, so a pose recovered from a
  matrix needs this before `setHomePosition()`.

## `osgx/CameraActions.hpp`

Plain `osg::Callback` subclasses meant to be attached via `ActionsManipulator<Base>::addUpdateCameraCallback()`, driven by real `osgAnimation::Motion`/`CompositeMotion` timing rather than hand-rolled elapsed/duration math.

- `Viewpoint` (`osgx/Viewpoint.hpp`, see below).
- `FlyToCallback` — animates the camera through one or more `Viewpoint` legs (eye lerped, orientation slerped — never lerping two `lookAt()` centers directly). `osgAnimation::Motion::CLAMP` (default): on arrival, writes the exact final pose, resyncs the manipulator via `setByMatrix()`, then goes permanently inert. `Motion::LOOP`: the whole path repeats forever (author a waypoint list whose ends coincide for a seamless loop — same convention as `osg::AnimationPath`). `ease` is any `float(float)` callable (`defaultEase` = `InOutCubicFunction`), shared across every leg.
- `ShakeCallback` — decaying rotational jitter, right-multiplied onto whatever's already in the camera's view matrix (never touches the manipulator's own state). `CLAMP` (default) decays once and goes inert; `LOOP` repeats for a persistent "idle rumble."

See `examples/osgx-manipulator.cpp` for patrol (`LOOP`) and arrival-latch usage, and the `osgx/Cursor.hpp` section below for composing `OrbitAxisManipulator` with `CursorCapture`.

## `osgx/Cursor.hpp`

Cursor tracking, visibility, and soft capture, built purely on portable `osgGA`/`osgViewer`
virtuals (`GraphicsWindow::useCursor()`, `View::requestWarpPointer()`, `GUIEventAdapter`). Used to
live under `osgx::platform` (grouped there because that's where the motivating need — picking —
first came from), but collapsed into plain `osgx::` since none of it actually needs X11; see
[PLATFORM.md](PLATFORM.md) for the one piece that's genuinely platform-specific
(`isCursorInWindow()`).

- `setCursorVisible(view, visible=true)` / `warpCursor(view, x, y)` — small standalone action
  helpers (not a get/set pair — OSG's `GraphicsWindow` has no visibility getter of its own).
- `CursorState` — thread-safe, event-driven cursor position (`x()`/`y()`) plus `inWindow()` and
  `yIncreasingDownwards()`, the generalized, picking-agnostic version of `osgx::PickReadback`'s
  positional half. `yIncreasingDownwards()` mirrors the real `GUIEventAdapter::
  getMouseYOrientation()` of whichever event last updated the state — pass it (not a hardcoded
  literal) as `windowToNDC()`/`unprojectToPlane()`'s own `yIncreasingDownwards` argument
  ([`osgx/Projection.hpp`](#osgxprojectionhpp) below documents why that value is real per-platform/
  per-event state and can't be safely guessed). Fail-safe default is `false` - `(0, 0)` at the
  bottom-left, matching GL/OSG's own native NDC/framebuffer convention - until the first refresh.
- `CursorHandler` — a `GUIEventHandler` that forwards MOVE/DRAG events into a `CursorState`.
  Always returns `false` so the active manipulator (or any other handler) still sees the event.
- `CursorCallback` — an `osg::NodeCallback` that fires a `std::function<void(int, int)>` every
  update traversal with the current cursor position; the consumer decides what "follow" means
  (reposition a HUD quad, unproject onto a world plane, drive a rendered software cursor).
  Optionally takes a second `std::function<bool()>` (`inWindowCheck`), polled every traversal to
  refresh `CursorState::inWindow()` — deliberately not a hard call into
  `osgx::platform::isCursorInWindow()` (this header is core; that function lives in the optional,
  X11-only `osgx::platform` module), so a caller built with `OSGX_PLATFORM` wires it in explicitly:
  `[cam]{ return osgx::platform::isCursorInWindow(cam); }`.
- `makeCursorUniformCallback(state, uniform, inWindowCheck={})` — convenience factory, not a new
  class: builds a `CursorCallback` whose `fn` pushes `state`'s live position + in-window flag into
  the caller-owned `uniform` (must be `FLOAT_VEC3`: x, y, `inWindow ? 1.0 : 0.0`) every update
  traversal. Deliberately a plain `Uniform` + update callback, not a `StateAttribute` pushing the
  uniform directly — see `osgx::LightSet::apply()`'s own history in [`osgx/Light.hpp`](#osgxlighthpp)
  for why that specific shortcut is unreliable under a sibling `Program`'s `StateAttribute::OVERRIDE`.
- `CursorCapture` — a `GUIEventHandler` implementing the standard hide+warp+accumulate trick for
  turntable/FPS-style relative-motion look controls: while `setCaptured(true)`, hides the cursor
  and re-centers it on every move, accumulating the delta for `consume()` to poll once per update
  traversal. **Not** true OS-level pointer confinement (nothing stops the cursor visibly darting to
  the screen edge for one frame between warps on some window managers) — that needs real
  `XGrabPointer` work. Deliberately not wired into
  `OrbitAxisManipulator` directly — compose the two at the application level instead (add both as
  event handlers, feed `consume()`'d deltas into `orbitByDelta()`); see `examples/osgx-manipulator.cpp`.

## `osgx/Projection.hpp`

CPU-side screen/world projection helpers — the C++ twin of a shared GLSL snippet, and a general
primitive for cursor/screen-driven world-space interaction (a mouse-dragged gizmo, a ground-plane
pick, a HUD element following a 3D point). Not cursor-specific itself and has no dependency on
`osgx::CursorState`/`CursorCallback` — it earned its own header rather than living in `Cursor.hpp`
for that reason. Motivated by `~/dev/osgSlug/examples/python/pyosgslug-cone-widget.py`'s prototype,
whose own `make_unprojector()` reconstructed a camera basis from fovy/aspect by hand (a workaround
only needed because the Python bindings there have no bound `vec * matrix` operator); this instead
inverts `view*projection` directly, which also works for orthographic projections, unlike
fovy/aspect reconstruction.

- `windowToNDC(viewport, x, y, yIncreasingDownwards)` — window/event coordinates → NDC
  (`[-1, 1]^2`, Y-up). `(x, y)` must be window-absolute (same space as `GUIEventAdapter::getX()`/
  `getY()`); `yIncreasingDownwards` must match that same event's own
  `GUIEventAdapter::getMouseYOrientation()` — real per-platform/per-event state, not something safe
  to default.
- `Ray { osg::Vec3d origin, direction; }` — `direction` is unit length.
- `unprojectRay(camera, ndcX, ndcY)` — casts a world-space `Ray` from `camera` through an NDC
  point, via `inverse(view*projection)` evaluated at the near/far planes.
- `intersectRayPlane(ray, plane, outPoint)` — ray/plane intersection; `plane` must be normalized
  (`a²+b²+c²=1` — same precondition as `osg::Plane::distance()`, which this reuses directly).
  Returns `false` for a parallel ray or a hit behind the ray's origin.
- `unprojectToPlane(camera, viewport, x, y, yIncreasingDownwards, plane, outPoint)` — one-call glue
  of the three above; this is exactly what the cone-widget prototype's `make_unprojector()` +
  `ndc_from_event()` + its own z=0-plane solve did by hand, per MOVE event.
- `unprojectPoint(camera, ndcX, ndcY, ndcDepth)` — single-point unproject at an explicit depth,
  the CPU-side twin of the shared GLSL `osgx_Unproject(vec2 ndc, float depth)` below, mirroring
  its signature exactly (unlike `unprojectRay()`, which only ever exposes the near/far pair
  together). Motivated by the `osgx-aoe` example's Mode 2: reading a G-buffer depth sample back
  to the CPU at the cursor's pixel and turning that `(x, y, depth)` triple into a world point.
- `DepthProjectionCallback(name="osgx_depthProjection")` — a `Camera::DrawCallback` that records
  the projection a camera actually drew with into two `FLOAT_MAT4` uniforms, `name` and
  `name + "Inverse"`, for a later pass that samples that camera's depth. Install it as the
  depth-producing camera's post-draw callback and add `getProjection()`/`getProjectionInverse()`
  to the consuming pass's StateSet. OSG clamps each camera's near/far privately during cull, so
  neither the producing camera's `getProjectionMatrix()` nor the consuming pass's own
  `osg_ProjectionMatrix` is the matrix the depth was written with; the one `osg::State` holds
  right after the producing camera draws is.
- `ViewMatrixCallback(name="osgx_viewMatrix")` — the view-matrix sibling of
  `DepthProjectionCallback`: an `osg::NodeCallback` that records the view matrix a camera actually
  renders with into `FLOAT_MAT4` uniforms `name` and `name + "Inverse"` (`getView()`/
  `getViewInverse()`; `getViewMatrix()` is a thread-safe CPU copy), for a later pass that reads
  view-space data the camera wrote. Install it as the producing camera's cull callback.
  `CullVisitor::apply(Camera&)` pushes the camera's modelview before running its cull callback, so
  the top of the modelview stack there is the camera's effective view (its own view combined, per
  its reference frame, with the enclosing view and any transforms above it). The view is final
  before cull starts, so a cull-time capture always matches the frame being drawn; the
  projection is not (near/far is clamped during cull), which is why `DepthProjectionCallback`
  captures at draw time instead. The uniforms are shared: with several views culling the camera
  (stereo, slaves) the last cull wins. Under `DrawThreadPerContext` the consuming StateSet must
  be `DYNAMIC`.
- The `osgx::projection` shader-library catalog (a catalog tag, not a C++ namespace — see
  [Namespaces](#namespaces); registered by `osgx::Library`) has three entries:
  - `#pragma osgx::projection UNPROJECT` → `vec3 osgx_Unproject(vec2 ndc, float depth)`, matching
    `unprojectRay()`'s own math exactly, through the drawing camera's own `osg_ProjectionMatrix`/
    `osg_ViewMatrixInverse`.
  - `#pragma osgx::projection DEPTH` → `float osgx_LinearizeDepth(float depth, mat4
    projectionMatrix)` (depth-buffer sample → distance from the camera along the view axis),
    deriving near/far from `projectionMatrix`'s own entries.
  - `#pragma osgx::projection VIEW_POSITION` → `vec3 osgx_ViewPositionFromDepth(vec2 uv, float
    depth, mat4 inverseProjection)` ([0, 1] texture coordinate + raw depth sample → view-space
    position).

  `DEPTH` and `VIEW_POSITION` take the matrix as a parameter because the depth usually comes from
  a different camera than the one drawing the consuming pass; pass them
  `DepthProjectionCallback`'s uniforms.

## `osgx/SDF.hpp`

A small catalog of pure, closed-form 2D signed-distance functions (negative = inside), published
only as a GLSL shader-library entry — there is no CPU-side counterpart, unlike `Projection.hpp`'s
CPU/GLSL twins, since these are pure per-fragment shape tests with no meaningful CPU-side
analogue. Extracted 2026-09-18 from `osgSlug`'s `Atlas.shaders.cpp`, which originally defined
these itself (as `osgSlug_SDF_*`) to back its own `slughorn::Mask` dispatch — every one of them
was already pure math with zero dependency on osgSlug's own state, a clean extraction boundary.
`osgSlug` now consumes the shared catalog instead of defining its own copies; only the
Mask-struct-specific dispatch/coverage/MSDF glue stayed behind in `osgSlug`, since that part IS
genuinely osgSlug-specific.

- The `osgx::sdf` catalog's `#pragma osgx::sdf SHAPES` entry expands to all
  nine functions below at once (not individually-selectable tags the way `Projection.hpp`'s
  `UNPROJECT`/`DEPTH` are): a `Mask`-style runtime dispatch needs every shape function compiled
  in regardless of which one is actually active per-fragment, so no real caller would ever want
  a subset.
- `float osgx_SDF_Circle(vec2 p, vec2 center, float r)`
- `float osgx_SDF_Rect(vec2 p, vec2 center, vec2 halfExtents)`
- `float osgx_SDF_Capsule(vec2 p, vec2 a, vec2 b, float r)`
- `float osgx_SDF_Arc(vec2 p, vec2 center, float r, float angleStart, float angleEnd)` — filled
  pie sector; angles in radians, standard math convention (0 = +X, CCW positive).
- `float osgx_SDF_ArcBand(vec2 p, vec2 center, float r, float angleStart, float angleEnd, float strokeHalfWidth)`
  — a stroked arc (annular band along an arc), not a filled sector.
- `vec2 osgx_SDF_Rotate(vec2 p, float angle)` — rotates `p` by `angle` (CCW, radians); every
  rotatable shape below pre-rotates its query point by `-rotation` into the shape's own local
  frame, same trick each time.
- `float osgx_SDF_Hexagon(vec2 p, vec2 center, float r, float rotation)` — flat-top at `rotation=0`.
- `float osgx_SDF_Octagon(vec2 p, vec2 center, float r, float rotation)`
- `float osgx_SDF_Star(vec2 p, vec2 center, float r, float points, float innerRatio, float rotation)`
  — `points` rounded to the nearest integer ≥ 3; `innerRatio` in `[0, 1]` (0 = sharpest spikes,
  1 = a regular n-gon).

Hexagon/Octagon/Star are Inigo Quilez's exact SDFs
([iquilezles.org/articles/distfunctions2d](https://iquilezles.org/articles/distfunctions2d/)).
Two names changed during the extraction to match `slughorn::Mask::Type`'s own vocabulary (the
actual public data-model API) rather than the GLSL functions' own previously-independent names:
`osgSlug_SDF_Box` → `osgx_SDF_Rect`, `osgSlug_SDF_Pie` → `osgx_SDF_Arc`. Every other name carried
over unchanged (just the `osgSlug_` → `osgx_` prefix swap).

### Baked distance fields: `SAMPLING`, `TEXTURE`, and the `SDF` attribute

The same header also renders BAKED SDF/MSDF textures from any producer (msdfgen, slughorn's
exporter, a hand-authored PNG) - osgx only ever consumes them, never generates them.

- `#pragma osgx::sdf SAMPLING` - pure helpers: `osgx_SDF_Median(vec3)`,
  `osgx_SDF_ScreenPixelRange(vec2 uv, vec2 texSize, float pixelRange)` (Chlumsky's screenPixelRange,
  derivative-driven, so correct under magnification/minification/rotation), and
  `osgx_SDF_CoverageFromDistance(float d, float screenPixelRange)`.
- `#pragma osgx::sdf TEXTURE` - declares the `SDF` attribute's inputs and
  `float osgx_SDF_Coverage(vec2 uv)` (tile-local `uv` in `[0, 1]`). Must be listed after
  `SAMPLING`: `#pragma osgx::sdf SAMPLING,TEXTURE`. Requires `#version 430`+.
- `osgx::SDF::makeTexture(image)` - builds the `Texture2D` a distance field must be sampled from (bilinear, no
  mipmaps, clamped; a single-channel grayscale PNG, which OSG loads as `GL_LUMINANCE`, is relabeled
  `GL_RED`/`GL_R8`). Loading a whole atlas from a glTF manifest: `docs/GLTF.md`, "`osgx_sdf`".
- `osgx::SDF` - a `StateAttribute` (CAPABILITY member 3; `osgx::sdf` and `osgx::sdf.texture` slots) holding
  the texture, `sdfType` (`SDFType::SDF`/`SDFType::MSDF`), `pixelRange` (texels, msdfgen's `-pxrange`), and
  `uvRect` `(u0, v0, u1, v1)` (whole-texture space; `v0 > v1` flips the tile). Same design as
  `Material`/`GridSettings`.

## `osgx/Grid.hpp`

- `Grid` draws a procedurally generated, antialiased grid as either a screen-space overlay or a perspective ground plane. The shader is adapted from Ben Golus's [The Best Darn Grid Shader (Yet)](https://bgolus.medium.com/the-best-darn-grid-shader-yet-727f9278b9d8) (credited in `src/Grid.cpp`/`src/osgx/Grid.hpp` as well).

## `osgx/Shapes.hpp`

- `VertexLayout` — the generic-attribute locations (position/normal/uv) a generated `Polyhedron` installs, both through Geometry's conventional arrays (bounds/compatibility) and as explicit generic attributes (core-profile shaders).
- `Polyhedron` — an `osg::Geometry` built from `vertices` + `Face` list (each face: vertex indices + optional per-corner UVs). `rebuild()` mutates the existing backing arrays in place rather than replacing them (same "don't reallocate every frame" lesson `osgx::LightMarkers` reuses). Per-face custom attributes via `setFaceVertexAttribute()`/`setFaceAttribute()`/`removeAttribute()`; `faceNormal()`/`faceUp()`/`restingOffset()`/`faceRestingOffset()` for placement queries; `isometricFaceUV()` static helper.
- `Cube`, `Tetrahedron`, `Octahedron`, `Icosahedron`, `Dodecahedron`, `PentagonalTrapezohedron` — concrete `Polyhedron` subclasses, each constructible from `(center, radius, layout)` (`Cube` also takes `(center, size, layout)`).

## `osgx/Shader.hpp`

Generic, line-oriented GLSL library expansion — a reusable snippet catalog rather than a
project-specific search-and-replace pass. Register one or more catalogs (`osgx::registerShaderLibs()`),
then expand `#pragma` directives in shader source via `osgx::resolveShaderLibs()`. Registered
namespace names are case-insensitive; library names also ignore non-alphanumerics and a leading
`osgx_`, and a library's GLSL-function alias matches too. A pragma accepts comma-separated library
names, or `*` for a whole catalog; either way the libraries are spliced in registration order, not
request order. A trailing `// comment` is ignored, and pragmas for unregistered namespaces (e.g.
OSG's `import_defines`) are left untouched.

- A library's own source is expanded the same way, so libraries may pull in other libraries; one
  that pulls itself in (directly or through others) throws, as do an unknown library name and an
  empty pragma.
- Every request is spliced, wrapped in an include guard (`#ifndef OSGX_LIB_<namespace>_<lib>` /
  `#define` / `#endif`, like a C header), so the GLSL preprocessor compiles only the first *active*
  copy of a library requested more than once - directly, through other libraries, or in several
  `#if`/`#else` branches. Guards are per shader object: a library with function bodies still
  belongs in only one shader object per Program.
- Python: `osgx.resolveShaderLibs(src)` and `osgx.registerShaderLibs(namespace, [(name, glslName,
  source), ...])`.

This header also holds `Hook`/`HookList`/`applyHooks()` — the shader-object *substitution*
counterpart to the text-splicing above. A Program-building call site (e.g.
`osgx::PBRScene::create()`) declares which `Hook` slots it supports as a
`defaults` `HookList`; a caller overrides only the slots it cares about via its own `HookList`,
via one shared enum/mechanism instead of each call site growing its own `osg::Shader*
someHook=nullptr` parameter. `applyHooks()` guarantees exactly one shader ends up attached per
supported slot, always — never zero, never two (GLSL permits one body per function, so an override
substitutes the built-in rather than competing with it).

### Shader/Program compile caching

OSG dedupes a `Shader`'s real GL compile (and a `Program`'s GL link) by *instance identity*, not
source content: N `Program`s each holding their own freshly-`new`'d `Shader` with byte-identical
source recompile independently every time, and N `StateSet`s each holding their own `Program` link
independently too. `cachedShader(type, src, tag="")` and `cachedProgram(name, shaders, tag="")`
make sharing the outcome the default for source that's likely to repeat — a library's own default/
no-op shader constants (`Shadow.cpp`'s `osgx_ShadowFactorHookMulti`, `PBRScene`/`PBRDeferred`'s
hook-default fallbacks), or a whole static Program with no caller-supplied customization
(`PixelText`, `Grid`, gizmos, `ShadowMap`'s depth/distance-only Programs). Both are process-wide and
never evicted, same tradeoff as the `shaderLibCatalogs()` registry above; wrong for source built
fresh with caller-specific data baked in as a literal, since that text never actually repeats.
`tag` joins the cache key as an independent sharing group — not an opt-out, a caller wanting no
sharing simply doesn't call these.

`cachedProgram()` returns the SAME `Program` object to every caller for a given (name, tag,
shaders) — editing it later (live shader-reload tooling, or mutating `label.stateSet`'s Program
from Python) changes every instance sharing it. `detachProgram(stateSet)` is the escape hatch:
it replaces a `StateSet`'s Program with a private deep copy (every attached `Shader` cloned too,
via `osg::CopyOp::DEEP_COPY_STATEATTRIBUTES`) at the same ON/OVERRIDE/PROTECTED value, for editing
one instance without touching the others.

Python: `osgx.cachedShader(type, src, tag="")`; `osgx.cachedProgram(name, shaders, tag="")` where
`shaders` is a list of `(type, src)` or `(type, src, role)` tuples; `osgx.detachProgram(stateSet)`.

## `osgx/Skinning.hpp`

Generic mesh vertex attributes and linear blend skinning, independent of any file format.

- `TANGENT_ATTRIBUTE` (7), `JOINT_INDICES_ATTRIBUTE` (8), `JOINT_WEIGHTS_ATTRIBUTE` (9) and their
  GLSL names `osg_Tangent`, `osgx_JointIndices`, `osgx_JointWeights`. `bindMeshAttributes(program)`
  binds the names to the locations.
- The `"osgx::skinning"` catalog: `SKINNING_DECL` (`struct osgx_SkinnedVertex` and the
  `osgx_ApplySkin(position, normal, tangent)` prototype a vertex shader calls) and `JOINT_INPUTS`
  (the joint attributes plus `mat4 osgx_jointMatrices[]`, a storage buffer at the `osgx::joints`
  slot).
- `SKINNING_HOOK_IDENTITY` and `SKINNING_HOOK_LINEAR_BLEND`: complete VERTEX sources defining
  `osgx_ApplySkin()`, for the `Hook::Skinning` slot. Pass them through `resolveShaderLibs()`.

- `Skin(joints, inverseBindMatrices)`: a skeleton's joint palette source. Palette entry `i` is
  `inverseBind[i] * jointWorld[i] * inverse(meshWorld)`, read from the joint `MatrixTransform`s'
  current matrices; whatever moves the joints is independent of the `Skin`. `attach(mesh)` gives
  `mesh` its own palette (a `MatrixfArray` storage buffer bound at the `osgx::joints` slot) and a
  `SkinPaletteCallback` that recomputes it every update traversal. One `Skin` can be attached to
  several meshes.

The glTF loader fills these attributes and builds one `Skin` per glTF skin, attached to each node
that references it.

## `osgx/PBR.hpp`

Reusable BRDF GLSL snippets and the `Material` `StateAttribute`, living flat in `osgx::` (not its
own namespace — the `"osgx::pbr"` catalog tag is a conventional shader-lib
key only, unrelated to the C++ namespace; see [Namespaces](#namespaces) below).

- GLSL snippets — GGX distribution, Schlick Fresnel, Smith geometry — plain function-body
  snippets, concatenated into a consuming fragment shader via `resolveShaderLibs()`, not full
  shaders of their own.
- Per-light BRDF response — `DIRECT_SPECULAR` (Cook-Torrance), `DIRECT_DIFFUSE` (Lambert),
  `DIRECT_LIGHT` (both, against an `osgx_Material`) and `DIRECT_LIGHT_SPHERE` (sphere-light
  specular widening; also needs `Light.hpp`'s `SPHERE_LIGHT_SPECULAR`). They take a light
  direction and radiance, not a `LightSet`, so any light source can drive them.
- `Material` — a `StateAttribute` carrying PBR material factors (base color/roughness/metallic/
  occlusion/emissive factor/alpha mode + cutoff) and up to four texture maps, applied via ONE
  `std140` uniform block - no per-material uniforms, and no sampler uniforms to set.
- Material read side — `MATERIAL_INPUTS` (the `osgx_materialInputs` buffer plus four samplers
  that declare their own units via `layout(binding)`), `GET_MATERIAL` (`osgx_GetMaterial(bcUV,
  ormUV)` → `osgx_Material`), `GET_SHADING_NORMAL` (normal map + derivative-TBN fallback,
  fragment-only), `GET_EMISSIVE`, and `GET_ALPHA`. Any shader reading any `osgx::Material` -
  hand-built or glTF-loaded - uses these; nothing here is glTF-specific. `osgx_GetAlpha()`
  returns 1.0 for `OPAQUE` materials (glTF ignores their alpha; it is often unrelated mask data).

Direct lights (`Light`/`LightSet`/`LightSource`/`OrbitLightRig`) split out to `osgx/Light.hpp` 2026-09-23 -
see that file's own section below. This file has no C++ dependency on it; a consumer wanting both
includes both, same as always via the `osgx.hpp` umbrella.

## `osgx/Light.hpp`

Typed direct lights (Point/Directional/Spot, plus a Sphere variant via nonzero `sourceRadius` -
not a fourth type) and their Material-free GLSL: radiance per type, `LIGHT_SAMPLE`,
`SPHERE_LIGHT_SPECULAR`, and the `osgx_DirectLighting()` contract (`DIRECT_LIGHTING_*`). Its
snippets are the `"osgx::light"` catalog; the BRDF response to a light is `PBR.hpp`'s. The full
default direct-lighting hook pulls three lines, in this order:

```glsl
#pragma osgx::pbr MATERIAL_STRUCT, D_GGX, G_SCHLICK, G_SMITH, F_SCHLICK
#pragma osgx::light POINT_LIGHT_RADIANCE, LIGHT_UNIFORMS, DIRECTIONAL_LIGHT_RADIANCE, SPOT_LIGHT_RADIANCE, LIGHT_SAMPLE, SPHERE_LIGHT_SPECULAR
#pragma osgx::pbr DIRECT_SPECULAR, DIRECT_DIFFUSE, DIRECT_LIGHT, DIRECT_LIGHT_SPHERE
```

A consumer that only calls `osgx_DirectLighting()` needs just `#pragma osgx::pbr MATERIAL_STRUCT`
+ `#pragma osgx::light DIRECT_LIGHTING_DECL`.

Vocabulary note: this codebase calls the group "direct" lights, not glTF's "punctual" - glTF's
`KHR_lights_punctual` is explicitly size-zero, and the Sphere variant (nonzero `sourceRadius`) is
not, so "punctual" would misdescribe it. "Direct" instead answers the question that actually
matters here: computed explicitly per-light, as opposed to baked/prefiltered ambient/IBL.

- `Light` — a light's description, the counterpart of `osg::Light` but a plain value type (the `StateAttribute` role belongs to `LightSet`): `type` (`Light::Type::Point`/`Directional`/`Spot`), `color`, `intensity`, `innerConeAngle`/`outerConeAngle` (radians, spot only), and `falloff` (`Light::Falloff`)/`range`/`rangeNear` (point and spot only). An aggregate, so C++ builds one with designated initializers (`{.type = osgx::Light::Type::Spot, .intensity = 40.0f}`); unnamed members keep their defaults (a white point light of intensity 1, inverse-square). Python: `osgx.Light(type=..., intensity=...)` takes any subset of the member names as keywords; the enums are `osgx.Light.Type`/`osgx.Light.Falloff`.
- `LightSet` — a `StateAttribute` owning a `std140`-uniform-block-backed array of typed direct lights (`Light::Type::Point`/`Directional`/`Spot`; a sphere light is a `Point`/`Spot` with non-zero `sourceRadius`, not a fourth type) Construct it, then attach it through `StateSet::setAttributeAndModes()` (size `MAX_LIGHTS`, zero-initialized, everything off until `setPoint()`/`setDirectional()`/`setSpot()`, each of which enables its slot). Its `apply()` binds the block's buffer only. Shaders loop the compile-time `OSGX_MAX_LIGHTS` bound and skip slots whose `enabled` flag is 0; `setEnabled()` toggles a configured light without changing its packed data. `LightGizmos` draws every enabled slot. Typed setters/getters (`getType()`, `getPosIntensity()`, `getColor()`, `getSourceRadius()`, `getDirection()`, `getSpotAngles()`, …) replace the old parallel-`osg::Uniform`-array contract.
- `Light::Falloff` / `LightSet::setFalloff(index, falloff, range, rangeNear)` — a point/spot light's distance falloff: `InverseSquare` (default, no cutoff, `range` ignored), `Windowed` (inverse square times `KHR_lights_punctual`'s window, zero at `range`), or `Linear` (full intensity inside `rangeNear`, linear fade to zero at `range`, no inverse square - classic attenuation start/end, e.g. SC2 M3 lights). Windowed/Linear need `range > 0` and `0 <= rangeNear <= range` (else `std::invalid_argument`). The typed setters reset a light to `InverseSquare`. `getFalloff()`/`getRange()` read it back; GLSL sees `osgx_Light.falloff`/`.range` (`OSGX_LIGHT_FALLOFF_*`), evaluated by `osgx_LightAttenuation()` in `LIGHT_SAMPLE`. Python: `osgx.Light.Falloff`, `LightSet.setFalloff()`.
- `LIGHT_SAMPLE` (`osgx_SampleLight(osgx_Light, worldPos)` → `osgx_LightSample{L, radiance, toLight, sourceRadius}`) — the Material-free per-light evaluation: picks the right `*_LIGHT_RADIANCE` function for the light's type and returns the incoming light, nothing about surface response. The seam between lights and materials: `DIRECT_LIGHTING_HOOK_DEFAULT` (and `Shadow.hpp`'s shadowed variant) consume it for PBR, and a Lambert/toon/NPR shader can consume it directly with no `osgx_Material` in scope - list `LIGHT_UNIFORMS, POINT_LIGHT_RADIANCE, DIRECTIONAL_LIGHT_RADIANCE, SPOT_LIGHT_RADIANCE, LIGHT_SAMPLE` on one `#pragma osgx::light` line.
- `OrbitLightRig` — the animated counterpart: an `osg::NodeCallback` that writes orbiting position/intensity into a `LightSet` every update traversal (for the subset of lights that should move; a `LightSet` can be shared between a static rig and an orbiting one).
- `LightSet::setDirection(index, direction)` — the direction counterpart of `setPosition()`: changes only a light's ray travel direction.
- Light index ownership: `setPoint()`/`setDirectional()`/`setSpot()` claim their index, and `acquireIndex()` claims and returns the lowest unclaimed one (`nullopt`/`None` when all `MAX_LIGHTS` are claimed). An index stays claimed while disabled, until `releaseIndex()` disables and unclaims it; `isClaimed()` reads it back. This is how `LightSource`s share a `LightSet` with lights configured by hand.
- `LightSource` — lights as scene-graph nodes, the counterpart of `osg::LightSource`. A `LightSource` carries a `Light` and, every update traversal, writes its world position and direction (its local -Z, the `KHR_lights_punctual` convention) into a `LightSet`, so it follows whatever transforms or animated joints sit above it with no application code. Unlike `osg::LightSource` it enables no state of its own (no `setStateSetModes()`): it finds the `LightSet` already in effect where it sits.
  - Which `LightSet`: the one in effect at the node's place in the graph, by OSG's StateSet inheritance along the update visitor's node path - the nearest one wins unless an ancestor's is `OVERRIDE` and the nearer one is not `PROTECTED`. `setLightSet()` binds one explicitly instead (`nullptr` returns to inheritance). In a deferred pipeline, put the `LightSet` on a common ancestor of the geometry pass and the lighting pass: both inherit it, and the geometry pass ignores it.
  - A nearer `LightSet` replaces the inherited one rather than adding to it, like any `StateAttribute` with the same (type, member) - every `LightSet` claims `CAPABILITY`/member 1. Geometry under a subgraph with its own `LightSet` is lit only by that set's lights, and `LightSource`s there write only into it: this is how lights are scoped to a region (a room, a showcase). Lights meant to reach everything go in one shared `LightSet` high in the graph (`OVERRIDE` if a nearer one must not hide it). `test/osgx_LightSource.py` covers sibling branches resolving different `LightSet`s.
  - Which index: `acquireIndex()` on first contact, configured from the `Light`; released on destruction or when the node moves to a different `LightSet`. With every index claimed the node warns once, stays dark, and retries each traversal. `getLightSet()`/`getIndex()` report the binding (null/`nullopt` before the first update traversal).
  - World space is `osg::computeLocalToWorld()` of the node path: it starts after the last `ABSOLUTE_RF` camera and includes `RELATIVE_RF` cameras' view matrices (identity for osgx's render-pass cameras). It runs in update, not cull: the `LightSet` holds world space, which needs no camera, and `osgx::gltf`'s animation callback sets every joint before traversing them, so a light under an animated joint sees the current pose.
  - Limits: a `LightSource` reachable through several paths writes its one index once per path (the last visit wins); one removed from the graph but kept alive holds its index and last pose until destroyed.
  - The glTF loader creates `LightSource`s for `KHR_lights_punctual` lights ([GLTF.md](GLTF.md#lights-khr_lights_punctual)). `examples/osgx-lightsource.cpp` shows the relationship: one `LightSet` on the root, a hand-set key light on index 0, and `LightSource`s on spinning/bobbing transforms acquiring the rest (`new osgx::LightSource({.type = osgx::Light::Type::Spot, ...})`). Python: `osgx.LightSource`.

## `osgx/Gizmos.hpp`

Debug visualization for `LightSet` lights — deliberately not part of `osgx::debug`
(that's `GL_KHR_debug` integration specifically, not scene gizmos).

- `LightMarkers` — an `osg::Group` of depth-tested, real scene-space markers for point/sphere/spot lights (up to `MAX_LIGHTS`), rebuilt in place every update traversal from the live `LightSet`. Three orthogonal wireframe circles for a point/sphere light (sized to `max(sourceRadius, minMarkerRadius)`); a wireframe cone (ring + spokes) for a spot light, sized by its outer cone angle and `spotConeLength`. A light with a `Windowed`/`Linear` falloff also shows its reach, dimmer than its own marker: spheres at `range` (and `rangeNear` for `Linear`) for a point light; for a spot light the spokes run exactly `range` along the cone's edge, ending on the range sphere, plus a `rangeNear` ring for `Linear`. A directional light has no position and is never drawn here.
- `LightGizmos` — bundles `LightMarkers` with a non-depth-tested `POST_RENDER` overlay camera for directional lights (a wireframe plane + direction arrow, sized off the target scene's bounding sphere) into one addable `osg::Group`:
  ```cpp
  auto gizmos = osgx::make_ref<osgx::LightGizmos>(lights, scene, minMarkerRadius, spotConeLength);
  root->addChild(gizmos);
  ```
  `getMarkers()`/`getOverlay()` give access to the two pieces individually, for the (rarer) case where they need different parents in the scene graph.

See `examples/osgx-lights.cpp` for one shaded object cycling through every light type with live gizmo feedback.

## `osgx/IBL.hpp`, `CaptureCubeMap.hpp`, `GGXPrefilter.hpp`, `LambertianBake.hpp`

Reusable IBL GLSL snippets (the `"osgx::ibl"` catalog tag, same
flat-namespace/conventional-tag split as `PBR.hpp` above) plus environment-map loading, BRDF-LUT
baking, SH9/Lambertian diffuse irradiance, and cubemap readback helpers.

- `SharedBRDFLUT::create(lutSize)` — the process-wide BRDF-LUT cache. Deliberately named `create()`
  despite sometimes returning an *existing* cached LUT rather than baking a fresh one — see its own
  doc comment for the cache-or-create contract.
- `readCubeMapFaces()` / `BRDFLUTReadback` — CPU readback helpers for a baked cubemap/LUT.
- `CaptureCubeMap.hpp` — `CaptureCubeMap`, the low-level frame-driven reflection-probe primitive (six ordered FBO cameras capturing a caller-owned scene into a cubemap). `CaptureCubeMap::create()`/`::recapture()`.
- `GGXPrefilter.hpp` — GPU GGX prefilter construction, rebaking, and readback (`GGXPrefilter::create()`/`::rebake()`, `GGXPrefilterReadback::finish()`).
- `LambertianBake.hpp` — frame-driven GPU Lambertian/diffuse cubemap baking and readback (`LambertianBake::create()`/`::rebake()`, `LambertianCubeReadback::finish()`).

glTF-specific material and rendering integration lives with the loader in [`osgx::gltf`](GLTF.md) —
generic `osgx` does not depend on or duplicate its public shader interface.

## `osgx/CompressedTexture.hpp`

- `isBC7(GLenum format)` / `isBPTC(const osg::Image& image)` — the one place BC7/BPTC format
  detection (`GL_COMPRESSED_{RGBA,SRGB_ALPHA}_BPTC_UNORM`) lives; `isBPTC()` checks both an
  image's pixel format and internal texture format, since different producers (the `osgdb_dds`
  plugin, the glTF loader) settle those fields differently.
- `compressedFormatFor(GLenum format, bool sRGB)` — the sRGB or linear variant of a DXT1/3/5 or BC7
  internal format; any other format is returned unchanged. Set it on the image
  (`setInternalTextureFormat()`) before `makeCompressedTexture2D()`. The glTF loader does this from
  the texture's slot: color textures are sRGB, all others linear.
- `makeCompressedTexture2D(osg::Image* image)` — builds an ordinary `Texture2D`, except for BC7
  and sRGB DXT1/3/5 images, which get a `SubloadCallback` that uploads the authored block payload
  and mip chain directly (`glCompressedTexImage2D`/`glCompressedTexSubImage2D`), since core OSG does
  not classify those as compressed internal formats on its own. No mip levels are generated.
  Returns null for a null image.

DDS files (including BC7/DX10) load through the ordinary `osgDB` plugin path
(`osgDB::readImageFile()`), via `osgdb_dds` (`plugins/dds/`, gated behind `OSGX_BUILD_DDS`) — a
vendored, BC7/DX10-patched copy of OSG's own upstream DDS reader/writer, kept separate because
neither of the project's local OSG checkouts read DX10-header BC7 DDS files. See
`examples/osgx-bc7.cpp` for a full load-and-display example.

## `osgx/PBOTexture.hpp`

`PBOTexture` — an `osg::Texture2D` that uploads new frame data through a persistent-mapped PBO
ring (`glBufferStorage` with `GL_MAP_PERSISTENT_BIT`/`GL_MAP_COHERENT_BIT`) plus immutable
`glTexStorage2D` storage and a per-slot fence, instead of OSG's own `osg::Image` dirty-flag →
`glTexSubImage2D` path. Generalizes the upload pattern from the sibling `mbew` project's
`mbew-example-video-osg.cpp` — video is the motivating case, but nothing here is video-specific;
any high-frequency CPU→GPU source (camera feed, procedural data) is a valid `FrameSource`. Ring
state is buffered per GL context, same pattern as `osgx::debug::FrameAccumulator`.

```cpp
auto texture = osgx::make_ref<osgx::PBOTexture>(
	width, height, GL_RGBA,
	[]() -> const void* { return nextFrameBytesOrNullptr(); }
);
```

- `FrameSource = std::function<const void*()>` — returns a pointer to exactly
  `width*height*bytesPerPixel(format)` bytes of new frame data, or `nullptr` if no new frame is
  ready yet (a no-op upload for that subload). Called at most once per GL context, per frame.
- `getAverageWaitMilliseconds(contextID=0)` / `getAverageUploadMilliseconds(contextID=0)` — rolling
  CPU-wall-time averages (last 60 subloads): the isolated `glClientWaitSync` stall, and the whole
  per-subload cost (wait + memcpy + `glTexSubImage2D` submission), respectively. Deliberately CPU
  wall-clock time, not a GPU timestamp query — `osgx::debug`'s `ProfilerCallback`/
  `ProfilerFinalCallback` measure GPU execution time of a `Drawable`'s own draw call, which is both
  the wrong traversal step (texture upload happens during `StateSet` application, before
  `drawImplementation()`) and the wrong kind of time (GPU execution vs. CPU blocking) for what this
  answers.

See `examples/osgx-pbotexture.cpp` for a procedural-noise `FrameSource` that exercises the ring/
subload/fence plumbing without any real video decode involved.

## `osgx/Environment.hpp`

`Environment` — distant image-based lighting as one `StateAttribute`, the third lighting attribute
beside `Material` (surface) and `LightSet` (direct lights). It owns a prefiltered specular cubemap,
a diffuse irradiance cubemap, and the shared split-sum BRDF LUT, plus orientation, the
roughness-to-mip mapping, and diffuse/specular intensities in one `std140` uniform block (`osgx::environment`
slot). `setAttributeAndModes()` binds all of it (textures at the `osgx::environment.*` slots) and enables
`GL_TEXTURE_CUBE_MAP_SEAMLESS`.

```cpp
auto env = osgx::make_ref<osgx::Environment>(hdrImage);          // GPU bakes (GGX + Lambertian)
auto env = osgx::make_ref<osgx::Environment>(specCube, diffCube); // wrap existing cubemaps

if(env->getBakeRoot()) root->addChild(env->getBakeRoot());       // non-null while bakes are pending
stateSet->setAttributeAndModes(env);
```

- File loading is not part of the class: load first (`osgDB::readImageFile()`,
  `loadPrefilterCubemap()`), then construct.
- `setRotation(osg::Quat)` — world-space rotation; identity is the equirect's own orientation,
  `osg::Quat(-PI/2, Z)` matches the Khronos glTF-Sample-Viewer.
- `setMaxSpecularMip()` — the specular mip holding roughness 1.0. The bake constructor sets the
  bake's last level; the wrap constructor defaults to the texture's last level (Khronos-style KTX2
  prefilters need `levels - 2`).
- `describeTexture(texture)` - one texture as `WxHxFACES,Nmips,FORMAT` (e.g.
  `256x256x6,9mips,RGB32F`; a 2D texture has no `xFACES`; `none` for null). Log messages put it in
  brackets after what it describes: `"papermill-specular.ktx2" [256x256x6,9mips,RGB32F]`.
- `operator<<(std::ostream&, const Environment&)` - all three maps on one line, each via
  `describeTexture()`: `specular [256x256x6,9mips,RGB32F] diffuse [...] brdfLUT [...]`. For logging
  which bake a renderer got. Python: `str(environment)`.
- GLSL (`#pragma osgx::environment`): `ENVIRONMENT_INPUTS`; `ENVIRONMENT_SAMPLE` — Material-free
  `osgx_EnvironmentSpecular(R, roughness)`, `osgx_EnvironmentIrradiance(N)`,
  `osgx_EnvironmentBRDF(NdotV, roughness)`, `osgx_EnvironmentDirection(dir)`;
  `ENVIRONMENT_LIGHTING` — `osgx_EvaluateEnvironment(osgx_Material, N, V)` (needs
  `MATERIAL_STRUCT`/`F_MULTISCATTER` from `osgx::pbr`). All directions are world-space, Z-up.

## `osgx/Shadow.hpp`

Shadow mapping for any `LightSet`-lit scene (nothing here is glTF/PBR-specific;
`PBRScene::Options`/`PBRLightingPass::Options` take an `osgx::ShadowSet` as an optional input).
Lives flat in `osgx::` — the `"osgx::shadow"` catalog tag is a conventional shader-lib key only,
same split as `PBR.hpp`/`IBL.hpp` above.

Directional, spot, and point lights can all cast shadows, and any mix of them can be shadowed
**simultaneously** (`osgx::ShadowSet`, below) — up to `ShadowSet::MAX_SHADOWED_2D` directional/spot
maps and `MAX_SHADOWED_CUBE` point maps at once (both `2` by default).

- `ShadowMap::Coverage` — `center`/`radius` (the CASTER bound: what must be rendered into the depth
  map) and optional `receiverCenter`/`receiverRadius` (the RECEIVER bound: what must be able to
  *sample* the map correctly, e.g. a floor extending past the casting model — `0` radius, the
  default, means receivers never extend past the caster bound). `bound()` returns the merged
  `osg::BoundingSphere` every fitting call actually sizes its frustum/far-plane against.
- `ShadowMap::Options` — `size` (shadow-map resolution), `extent` (half-width of the orthographic
  frustum's box; `0` derives it from `coverage.bound().radius() * margin`), `margin` (scales both
  the derived `extent` and near/far — keeps near:far bounded to a healthy ratio regardless of scene
  scale, avoiding depth-precision collapse on a large scene), `bias`, `strength` (`0` = no effect,
  `1` = fully black).
- `ShadowMap` — owns the `PRE_RENDER` depth-only `camera` (directional/spot) or the
  `CaptureCubeMap`-backed `cubeCapture`/`casters` (point), plus `shadowMatrix`/`bias`/
  `normalOffset`/`strength`/`casterIndex` (which `LightSet` index this map shadows, default `0`) —
  read by `ShadowSet::add()`/`sync()`, not attached to a StateSet by `ShadowMap` itself.
  - `ShadowMap::create(lightDirection, coverage, options={}, hooks={})` — builds an **orthographic**
    depth-only camera (the physically-correct frustum shape for a directional, parallel-ray light)
    with its own minimal depth-only `Program` (`ON|OVERRIDE`) — a caster's own, potentially
    expensive, main-render `Program` never runs during the shadow pass. Not glTF-alpha-mask aware
    by design; a caller needing alpha-cutout shadows overrides the Program on that geometry's own
    StateSet. `hooks` may substitute `Hook::Skinning` (same contract `PBRGBuffer::create()`/
    `PBRScene::create()` take) — the depth-only Program's vertex shader calls `osgx_ApplySkin()`
    unconditionally, so a skinned caster's shadow tracks its animation instead of casting from the
    bind pose. Empty `hooks` (the default, every pre-existing caller) still shares one compiled/
    linked Program process-wide; a real override builds its own.
  - `updateMatrix()` — recomputes `shadowMatrix` from `lightView`/`lightProj` after mutating either
    directly.
  - `reposition(lightDirection, coverage, options={})` — repositions an *existing* `ShadowMap` in
    place (no new camera/FBO/depth-texture allocation), cheap enough to call every frame for an
    interactively-moving light (e.g. an ImGui-dragged direction). `create()` remains the right call
    for a light fixed at scene-build time. Call `ShadowSet::sync()` afterward if this map belongs
    to one.
  - `ShadowMap::createSpot(position, direction, outerConeAngle, coverage, options={}, hooks={})` —
    a spot light's map: a **perspective** depth-only camera at the light's position, looking along
    `direction` (ray travel direction and half-angle in radians, as `LightSet::setSpot()`),
    covering the outer cone. Near/far bracket the scene bound as seen from the light. Same
    camera/texture/uniforms as `create()`; perspective depth is non-linear, so a spot map usually
    wants a smaller `bias` (`osgx-shadow --type spot` uses `0.0005`). `hooks` — same contract as
    `create()`. `repositionSpot(...)` (same arguments, no `hooks`) is its `reposition()`.
  - `ShadowMap::createPoint(position, coverage, cubeSize=256, options={}, hooks={})` — a point
    light's map: an omnidirectional distance cube map (`CaptureCubeMap`, six real-time perspective
    views) since a point light needs visibility in every direction. `hooks` — same contract as
    `create()`, applied to the distance-only Program instead of the depth-only one.
    `repositionPoint(...)` is its `reposition()`.
- `ShadowSet` — aggregates however many `ShadowMap`s a scene has into the combined uniform arrays
  and `Hook::ShadowFactor` override `shader` that `PBRScene::Options::shadowSet`/
  `PBRLightingPass::Options::shadowSet` read:
  - `ShadowSet::create()` — builds an empty set ready for `add()`.
  - `add(map)` — registers `map` in the next free slot of whichever array matches its kind (2D for
    directional/spot, cube for point, auto-detected), writing its current uniform values
    immediately. Throws if that kind's array is already full or `map` is invalid.
  - `sync()` — re-reads every already-`add()`ed slot's current uniform values from its own
    `ShadowMap` — call after `reposition()`/`repositionSpot()`/`repositionPoint()` or any direct
    `bias`/`normalOffset`/`strength` edit on a member map.
  - `apply(stateSet)` — adds every uniform to `stateSet` and binds each active texture to its own
    `osgx::Library`-allocated texture unit. Call once after every `add()` this set will ever
    receive.
- `Hook::ShadowFactor` (`Shader.hpp`) — the slot `osgx_ShadowFactorForLight(int lightIndex, vec3
  worldPos, vec3 N)` fills. `Light.hpp`'s `DIRECT_LIGHTING_HOOK_DEFAULT` always calls it once per
  light in its loop — there is only one `osgx_DirectLighting()` implementation now, shadowed scenes
  and unshadowed scenes use the identical lighting loop. The default (no `ShadowSet` given) is a
  trivial `return 1.0` — zero shadow-map uniforms or samplers. A caller writing a fully custom
  `Hook::DirectLighting` can still call `osgx_ShadowFactorForLight()` directly (`#pragma
  osgx::shadow SHADOW_FACTOR_DECL`) — it's an independently linked contract, not bundled inside one
  all-or-nothing lighting hook.

See `examples/osgx-shadow.cpp` (standalone `LightSet` + `ShadowMap`/`ShadowSet` proof, live-
draggable light, `--type {directional,spot,point}`) and `examples/osgx-gbuffer.cpp` (the same
shadow map plugged into the deferred pipeline below). Gizmos: `osgx::FrustumGizmo` (directional/
spot — a live wireframe of the shadow camera's actual frustum) and `osgx::CaptureCubeGizmo` (point
— a wireframe cube at the capture's far-plane range), both in `Gizmos.hpp`, composed at the
application level alongside `LightGizmos`.

## `osgx/GBuffer.hpp`

Generic deferred G-buffer camera setup — not PBR-specific. `PBRGBuffer::create()` (see
[`osgx/PBRDeferred.hpp`](#osgxpbrdeferredhpp)) is built on top of this, and a non-PBR deferred
shader can use it directly too. Lives flat in `osgx::`, same
reasoning as `Shadow.hpp` above.

- `GBuffer::AttachmentFormat` — texture internal-format presets for one G-buffer color attachment: `RGBA8`
  (ordinary LDR color/albedo), `RGB16F` (signed `[-1,1]` data, e.g. a view-space normal, needing no
  encode/decode remap), `RGBA16F` (HDR color, e.g. emissive, which can exceed `1.0` before
  tonemapping), `RGBA32F` (real eye-space position, written straight from the vertex shader rather
  than reconstructed from depth — see `PBRGBuffer::positionTexture` below for why
  that reconstruction is unreliable across nested `PRE_RENDER` cameras).
- `GBuffer` — `camera` is the `PRE_RENDER` FBO pass that writes `colorTextures` (indexed exactly as
  passed to `create()`) plus `depthTexture`. The caller still owns adding `camera` to the scene
  graph.
  - `GBuffer::create(node, width, height, colorFormats, referenceFrame=RELATIVE_RF)` — `node` is a
    real 3D scene subgraph (a geometry pass, not a fullscreen quad), writing
    `colorFormats.size()` simultaneous color attachments (`COLOR_BUFFER0..N`, requiring
    `layout(location = n) out` declarations in the caller's fragment shader) plus a real
    `GL_DEPTH_COMPONENT24` depth attachment. `referenceFrame` defaults to `RELATIVE_RF` (composes
    with `node`'s own ancestor transforms/camera); pass `ABSOLUTE_RF` for a camera that should own
    its own fixed view/projection instead (`ShadowMap::create()` builds its own camera directly
    rather than going through this helper, since it's depth-only with no color attachments at all).

See `examples/osgx-gbuffer.cpp` for the full deferred pipeline (`PBRGBuffer` +
`PBRLightingPass`, both built on this), with SSAO, GTAO and CORTAO all running from the same
G-buffer and live ImGui controls for each. `o` cycles which one feeds
`PBRLightingPass::Options::aoTexture` (or `--ao ssao|gtao|cortao`), and a channel-by-channel
visualizer shows every stage: `0` the lit composite, `1`-`5` the G-buffer channels, `6` SSAO, `g`/`G` GTAO and its bent normals,
`7`/`8`/`9` CORTAO filtered/raw/bent normals (or `--view <key>`). Python: `osgx.GBuffer`/
`osgx.SSAO`/`osgx.GTAO`/`osgx.CORTAO`.

## `osgx/SSAO.hpp`

`SSAO` — hemisphere-kernel screen-space ambient occlusion, reading any G-buffer's view-space
normal + position channels directly and nothing else (glTF-material-shaped, hand-authored, or
otherwise). Ported from `OpenSceneGraph.py/examples/pyosg-lighting/11-sketchfab.py`'s proven-live
implementation: a 16-sample hemisphere kernel + a small tiled tangent-space noise-rotation
texture, a raw RTT pass, then a small box-blur RTT pass denoising it. `radius`/`bias` are live
`osg::Uniform`s — set them at any time, no pass rebuild needed. `aoTexture` (the blurred,
single-channel `GL_R8` result) plugs directly into `PBRLightingPass::Options::aoTexture` or any
other consumer wanting a generic occlusion mask.

- `SSAO::create(normalTexture, positionTexture, projectionMatrix, width, height, radius=0.5, bias=0.02)`
  — `projectionMatrix` is a caller-owned uniform this pass reads every draw, holding the
  projection the G-buffer was drawn with: a `DepthProjectionCallback` installed as the geometry
  pass camera's post-draw callback.
  `radius`/`bias` are scale-dependent (a sane radius is a small fraction of the scene's own
  bounding radius, not a fixed constant) — compute them from the scene being rendered.

## `osgx/ComputePass.hpp`

`ComputePass` — one compute dispatch followed by the `glMemoryBarrier()` its consumers need. The
compute sibling of `RTT`: it IS-A `osg::DispatchCompute`, so it goes into the scene graph like any
drawable and every `DispatchCompute` setter stays available. OSG 3.6 has no `StateAttribute` for
memory barriers, and without one the next pass (or draw) may read stale image contents, a silent
failure that varies by driver and timing; `ComputePass` issues the barrier right after its dispatch.

- `ComputePass(name, program=nullptr, barriers=TEXTURE_BARRIERS)` — `TEXTURE_BARRIERS` is
  `GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT`, what a texture-to-texture
  compute chain needs; `barriers=0` skips the barrier. Culling is disabled (a dispatch has no
  meaningful bound).
- `setComputeGroupsFor(width, height, localSizeX, localSizeY)` — enough workgroups to cover a
  pixel size, rounded up (the shader bounds-checks the remainder).
- `setRenderBin(number)` — ordering: OSG draws a render stage's bins in ascending number, so a chain
  of passes under one camera runs in bin order (e.g. `-3`, `-2`, `-1`, ahead of default-bin
  geometry at `0`).
- `bindImage(unit, texture, access, format, level=0)`, `bindTexture(unit, texture, uniformName)` —
  image-unit and sampler bindings on the pass's own StateSet.
- `setDefineEnabled(name, enabled)`/`isDefineEnabled(name)` — on/off `#pragma import_defines`
  switches; each new combination compiles (and OSG caches) one more Program variant.
- `setProgram()`/`getProgram()`, `setBarriers()`/`getBarriers()`.
- `ComputePass::createProgram(name, source)` (a Program with one COMPUTE shader),
  `ComputePass::createTexture(name, width, height, internalFormat)` (an image-store target: LINEAR,
  `CLAMP_TO_EDGE`, `DYNAMIC`).

The passes run in whatever render stage traverses them; for a screen-space effect, put them under a
camera that runs after the `PRE_RENDER` camera producing their inputs and before whatever samples
their outputs (e.g. directly under the viewer's main camera, as `GTAO`/`CORTAO` do). Python:
`osgx.ComputePass` (an `osg.DispatchCompute`; `bindImage()` takes an
`osg.BindImageTexture.Access`).

## `osgx/GTAO.hpp`

`GTAO` — Ground Truth Ambient Occlusion (Jimenez et al. 2016, "Practical Real-Time Strategies for
Accurate Indirect Occlusion"), as implemented by Intel's
[XeGTAO](https://github.com/GameTechDev/XeGTAO) (MIT; v1.30, ported from HLSL to GLSL). Horizon
based: per pixel, a few screen-space slices, each searched in both directions for the highest
horizon, with the visible arc between them integrated analytically (cosine-weighted). Smooth and
stable on its own, between `SSAO` and `CORTAO` in cost.

Same inputs and output contract as `SSAO`: a G-buffer's view-space normal and eye-space position
(background pixels left at 0), the caller-owned `projectionMatrix` uniform, and `aoTexture`
(`GL_R8`, `1.0` = unoccluded), so it plugs into `PBRLightingPass::Options::aoTexture` the same way.
Depth is read as `-position.z`, never from a depth buffer, so near/far are never needed.
Perspective projections only (off-center is fine).

- `GTAO::create(normalTexture, positionTexture, projectionMatrix, width, height, options={})` —
  `GTAO::Options`:
  - `radius` (0.5) — world-space occlusion radius, scale-dependent like `SSAO`'s.
  - `quality` — `Quality::LOW`/`MEDIUM`/`HIGH` (default)/`ULTRA`: slices x steps per slice of 1x2,
    2x2, 3x3 and 9x3.
  - `denoisePasses` (1) — 0 (no blur), 1 (sharp), 2 (medium) or 3 (soft) edge-aware 3x3 blurs.
  - `bentNormal` (false) — also writes `bentNormalTexture` (`GL_RGBA8_SNORM`: xyz = view-space bent
    normal, the average unoccluded direction; w = visibility).
- Compute passes, all `ComputePass` nodes under `node` (add it to the scene graph; same placement as
  `ComputePass` above), ordered by RenderBin `-5` to `-1`: depth prefilter (`depthTexture`, 5
  mips), the main horizon search, and the denoise chain (`intermediateDenoisePasses` ping-ponging
  `workingTextures`, then `finalDenoisePass` writing the outputs).
- Live: `setQuality()`/`getQuality()` (a define on the main pass, one Program variant per level),
  `setDenoisePasses()`/`getDenoisePasses()`, and `osg::Uniform`s `radius` plus XeGTAO's own
  heuristics with its defaults (`radiusMultiplier`, `falloffRange`, `sampleDistributionPower`,
  `thinOccluderCompensation`, `finalValuePower` — the overall darkness — and
  `depthMipSamplingOffset`), tuned by Intel against ray-traced ground truth.
- `noiseIndex` (0) — XeGTAO is designed to be followed by temporal anti-aliasing with a new noise
  index per frame; without one, keep it constant and let the denoiser smooth the fixed noise.

Python: `osgx.GTAO` (`GTAO.Quality`, `GTAO.Options`; `quality`/`denoisePasses` are properties).

## `osgx/CORTAO.hpp`

`CORTAO` — Circular Occluder Ray-Traced Ambient Occlusion (Daniel Isheden,
[theagentd/CORTAO](https://github.com/theagentd/CORTAO), MIT; the reference shaders, v1.0.0,
ported to plain GLSL). Per pixel it traces 16 rays against circular occluders built from a packed
depth/normal mip chain, using a precomputed occluder lookup table; occluders seen from behind
(backfaces) are detected heuristically and can be enlarged to avoid light leaking
(`backfaceThreshold`/`backfaceBoost`). Same inputs and output contract as `SSAO`/`GTAO`.

- `CORTAO::create(normalTexture, positionTexture, projectionMatrix, width, height, options={})` —
  `CORTAO::Options`:
  - `maxRadius` (0.5) — world-space maximum occlusion radius, scale-dependent.
  - `sampleCount` (16) — `CORTAO_SAMPLE_COUNT`, the primary quality/cost knob (4-32).
  - `filter` — the filter pass's mode (below).
  - `bentNormal` (false) — also writes `bentNormalTexture` (same layout as `GTAO`'s, w = occlusion;
    unfiltered).
- Compute passes under `node`, RenderBin `-3` to `-1`: prepass (linear depth plus a spheremap
  normal packed into `packedTexture`, `GL_R32UI`, every mip in one dispatch), main pass
  (`rawAoTexture`, occlusion quantized to 1/16), filter pass (`aoTexture`).
- `Filter`:
  - `TILED` (default, osgx's own) — the main pass's per-pixel randomness repeats every 4x4 pixels,
    and a depth/normal-aware 4x4 average covers all 16 phases at every pixel, cancelling the
    pattern on flat surfaces: smooth and frame-stable without temporal filtering.
  - `SPARSE` — CORTAO's own 5- or 13-tap prefilter (`setLargeFilter()`, `setFilterSymmetry()`). The
    reference intends it to be followed by temporal filtering (a new `randomSeed` per frame);
    on its own it leaves a regular lattice.
  - `NONE` — a copy of `rawAoTexture`.
- Live: `setSampleCount()`, `setFilter()`, `setLargeFilter()`, `setFilterSymmetry()` (defines: each
  first use of a new value compiles a Program variant), and `osg::Uniform`s named after the
  reference's `CORTAOConfigurationParameters`: `maxRadius`, `maxScreenspaceRadiusHeightRatio`,
  `mipBias`, `maxSlopeCompensation`, `backfaceThreshold`, `backfaceBoost`,
  `filterDepthSensitivity`, `filterNormalSensitivity`, `randomSeed` (constant unless a temporal
  filter follows).
- `CORTAO::createOccluderLookupTable(rayCount=16, directionResolution=24, radiusResolution=16)` —
  the 3D lookup table as an `osg::Image`, a C++ port of the reference
  `OccluderLookupTableGenerator.py`, built at startup (bit-identical to the reference's shipped
  `24x24x16x16_R16_UINT.bin`).

Python: `osgx.CORTAO` (`CORTAO.Filter`, `CORTAO.Options`; `sampleCount`/`filter`/`largeFilter`/
`filterSymmetry` are properties).

## `osgx/PBRScene.hpp`

Forward PBR for `osgx::Material` geometry: one Program (`PBR_VERTEX_SHADER` plus a fragment shader)
shading each material by whichever light sources are present.

- `PBRScene::create(node, options={})` attaches the Program (`ON|OVERRIDE`) to `node`'s StateSet.
  `PBRScene::Options`, every field optional:
  - `environment` — an `osgx::Environment` (image-based light), attached to the node. Without one
    the environment term is zero and surfaces are lit by the `osgx::LightSet` direct lights
    inherited from the scene graph and their own emissive.
  - `shadowSet` — an `osgx::ShadowSet` shadowing any mix of this scene's lights (see
    [Shadow.hpp](#osgxshadowhpp) below).
  - `hooks` — substitutes `Hook::Skinning` (`osgx_ApplySkin()`, e.g. `SKINNING_HOOK_LINEAR_BLEND`),
    `Hook::Tonemap` (`osgx_Tonemap()`), `Hook::DirectLighting` (`osgx_DirectLighting()`), and
    `Hook::ShadowFactor` (`osgx_ShadowFactorForLight()` — `shadowSet` above is the common-case way
    to set this).
  - `diagnostics` — adds the `debugMode`/`disableNormalMap`/`disableRoughnessMap`/
    `disableSpecularAA` uniforms returned in `PBRScene`.
- Imported StateSet defines: `OSGX_PBR_ENVIRONMENT` (set when an environment is given),
  `OSGX_PBR_DIAGNOSTICS`.

The Khronos glTF-Sample-Viewer setup is `osgx::gltf::loadEnvironment()` plus this (see
[GLTF.md](GLTF.md#rendering-gltf-content)). Python: `osgx.PBRScene.create(node,
osgx.PBRScene.Options(environment=env, ...))`.

## `osgx/PBRDeferred.hpp`

Deferred PBR for `osgx::Material` geometry: a geometry pass writing material-only G-buffer
textures, then a fullscreen lighting pass running the same `osgx_EvaluateEnvironment()`/
`osgx_DirectLighting()` logic as a forward PBR shader, against those textures.

- `PBRGBuffer::create(node, width, height)` — `node` becomes the child of a `PRE_RENDER` geometry
  pass (built on `GBuffer`) using `PBR_VERTEX_SHADER` (`PBR.hpp`). Textures: `albedoTexture`
  (rgb albedo, a ao), `normalTexture` (view-space normal, RGB16F), `materialTexture` (r roughness,
  g metallic), `emissiveTexture` (rgb HDR emissive, a alpha coverage), `positionTexture`
  (view-space position, RGBA32F), `depthTexture`. Position is written straight from the vertex
  shader, not reconstructed from depth: each nested `PRE_RENDER` camera clamps its own private
  copy of the projection during cull and never writes it back, so a projection read off the main
  camera does not reliably match the one the geometry pass used. `view` is a `ViewMatrixCallback`
  installed as the geometry camera's cull callback: `osgx_gbufferViewMatrix`/
  `osgx_gbufferViewMatrixInverse`, the view the G-buffer was rendered with, refreshed every frame
  with no application wiring.
- `PBRLightingPass::create(gbuffer, options={})` — a `POST_RENDER` fullscreen-quad
  pass. `PBRLightingPass::Options`, every field optional:
  - `environment` — same contract as `PBRScene::Options::environment`; without one the built-in
    shader's environment term is zero.
  - `tonemap` — `false` leaves the output linear HDR (no curve, no gamma) for further passes.
  - `hooks` — substitutes `Hook::Tonemap` (the `osgx_Tonemap()` definition),
    `Hook::DirectLighting` (the `osgx_DirectLighting()` definition), `Hook::ShadowFactor` (the
    `osgx_ShadowFactorForLight()` definition — `shadowSet` below is the common-case way to set
    this), or `Hook::DeferredLighting` (the whole fragment `main()`).
  - `shadowSet` — an `osgx::ShadowSet` shadowing any mix of this scene's lights (see
    [Shadow.hpp](#osgxshadowhpp) below).
  - `aoTexture` — multiplied into the ambient term (e.g. `SSAO`'s output).
  - `diagnostics`.
  - `hdrOutput` — renders into `hdrTexture` (RGBA16F, the G-buffer's size; alpha = G-buffer
    coverage, 0 where no geometry was drawn) instead of the window, for post passes to read
    (`TonemapPass` below). Always linear HDR: `tonemap` and any `Hook::Tonemap` are ignored (the
    hook logs a warning). `resize()` resizes it with the G-buffer.
- The pass stays `POST_RENDER` either way: compute passes feeding `aoTexture` (GTAO, CORTAO)
  dispatch in the main camera's render stage, after every `PRE_RENDER` camera, so post passes
  reading `hdrTexture` use later `POST_RENDER` orders.
- The pass binds `gbuffer.view`'s uniforms to rotate the G-buffer's view-space normal/position
  into world space (its own quad camera is `ABSOLUTE_RF`, so `osg_ViewMatrix` is identity there).
  Nothing needs updating per frame.
- The `osgx::gbuffer` catalog, for a `Hook::DeferredLighting` shader: `DEFERRED_LIGHTING_INPUTS`
  (`vUV`, the samplers `gAlbedo`/`gNormal`/`gMaterial`/`gEmissive`/`gPosition`,
  `osgx_gbufferViewMatrix`/`osgx_gbufferViewMatrixInverse`, `out vec4 fragColor`) and `GET_GBUFFER`
  (`struct osgx_GBuffer` and `osgx_GetGBuffer(uv)`). Pass the shader source through
  `resolveShaderLibs()`. The G-buffer textures bind at the `osgx::gbuffer.*` texture-unit slots.
- StateSet defines a custom lighting shader can import (`#pragma import_defines`): `OSGX_PBR_AO`
  (`aoTexture` set, sampled as `aoTex`), `OSGX_PBR_NO_TONEMAP` (`hdrOutput`, or `tonemap` off with
  no Tonemap hook), `OSGX_PBR_DIAGNOSTICS`,
  `OSGX_PBR_ENVIRONMENT`.

See `examples/osgx-gbuffer.cpp` for the full wiring (shadow camera, SSAO, and a per-channel
G-buffer visualizer) and `examples/osgx-gbuffer-comic.cpp`/`-blueprint.cpp`/`-edgewear.cpp` for
`Hook::DeferredLighting` shaders. Python: `osgx.PBRGBuffer`, `osgx.PBRLightingPass`,
`osgx.PBRLightingPass.Options`.

## `osgx/TextureView.hpp`

`TextureView` draws one 2D texture over the whole viewport, for inspecting intermediate render
targets (G-buffer attachments, AO, shadow maps, LUTs). It IS-A `osg::Camera`: `POST_RENDER` (order
0), `ABSOLUTE_RF`, `clearMask` 0, a fullscreen quad child, depth test and face culling forced off,
event focus disabled. It starts hidden (`nodeMask` 0).

- `show(texture, mode=Mode::RGB, channel=0)` / `hide()` / `isShown()`. `show(nullptr)` hides.
- `Mode`: `RGB` (as stored), `SRGB` (linear color, sRGB-encoded and clamped - albedo, emissive,
  HDR color), `SIGNED` (`* 0.5 + 0.5` - normals), `CHANNEL` (channel 0-3 as grayscale - scalar
  data such as roughness, metallic, AO in `albedoTexture.a`), `VIEW_DEPTH` (`-z / depthScale` -
  a view-space position texture).
- `setDepthScale()` - the view-space distance shown as white in `VIEW_DEPTH`.
- It only draws. The caller hides whatever else draws to the same pixels (e.g. the lighting
  pass), and the cameras that write the shown texture must keep running: an attachment nothing
  rendered into this frame shows undefined, camera-independent contents.

Python: `osgx.TextureView`, `osgx.TextureView.Mode`.

## `osgx/Tonemap.hpp`

`TonemapPass::create(hdr, options)` turns a linear HDR texture (`PBRLightingPass::hdrTexture`)
into display values in the window: a `POST_RENDER` fullscreen-quad camera at
`TonemapPass::RENDER_ORDER` (100), `ABSOLUTE_RF`, depth test off. Per pixel:

```glsl
color = hdr.rgb + sum(layer.texture.rgb * layer.strength);
color *= exp2(exposure);
color = osgx_Tonemap(color);
color = pow(color, vec3(1.0 / 2.2));
```

The curve and gamma are the lighting pass's own, so `PBRLightingPass` drawing to the window and
`hdrOutput` + `TonemapPass` give the same image (within one 8-bit step from the RGBA16F
intermediate).

- `Options`: `exposure` (EV stops, default 0), `exposureUniform` (an existing uniform to use
  instead - normally `Bloom::exposure`; must be a float named `TonemapPass::EXPOSURE_UNIFORM`,
  `"osgx_exposure"`, or `create()` throws `std::invalid_argument`), `hooks` (`Hook::Tonemap` substitutes the
  `osgx_Tonemap()` definition; default `TONEMAP_HOOK_DEFAULT`), `layers` (`{texture, strength}`
  entries added before exposure - bloom, lens dirt; any resolution).
- Result: `node` (the `osg::Camera`), `exposure` (live `float` uniform), `strengths` (one live
  `float` uniform per layer).
- Background: hdr alpha 0 means no geometry. The pass writes premultiplied alpha (`(color, 1)`
  on geometry, `(color, 0)` elsewhere) with `ONE, ONE_MINUS_SRC_ALPHA` blending, so the window's
  clear color shows on background pixels with the layers' tonemapped contribution added.
- Render order: passes between lighting and tonemapping (bloom) use `POST_RENDER` orders between
  0 and `RENDER_ORDER`; overlays drawn after tonemapping use higher ones.

Python: `osgx.TonemapPass`, `osgx.TonemapPass.Options`, `osgx.TonemapPass.Layer`.

## `osgx/Bloom.hpp`

`Bloom::create(hdr, options)` builds the glow around bright highlights of a linear HDR texture
(`PBRLightingPass::hdrTexture`) as a chain of fullscreen `RTT` passes (Jimenez, "Next Generation
Post Processing in Call of Duty: Advanced Warfare", SIGGRAPH 2014):

1. Prefilter (half resolution): a 13-tap downsample with Karis averaging (each 2x2 group weighted
   by `1 / (1 + luma)`, against flickering single bright pixels), then a soft-knee bright pass -
   luminance clamped to `maxLuminance` (hue preserved), color scaled by
   `smoothstep(threshold, threshold + knee, luminance)`. All three test the EXPOSED color
   (`hdr * exp2(exposure)`, what `TonemapPass` shows), so `threshold` 1 means display white
   whatever the exposure; the output is unexposed again, and `TonemapPass` exposes it with the
   image.
2. `levels - 1` further 13-tap downsamples, each half the size of the last.
3. Upsamples from the smallest level: `up[i] = mix(down[i], tent(up[i + 1]), scatter)`.

- `Options`: `threshold` (1.0), `knee` (0.5; 0 = hard cut), `maxLuminance` (8.0), `levels` (5,
  clamped so the smallest level is at least 2 pixels), `scatter` (0.7; 0 = tight, 1 = only the
  widest level), `exposure` (0), `renderOrder` (10).
- Result: `node` (a `Group` of the pass cameras), `texture` (half resolution, RGB16F, linear HDR),
  live uniforms `threshold`/`knee`/`maxLuminance`/`scatter`/`exposure`, `cameras` (in render order),
  `resize()`.
- Every pass is `POST_RENDER`, at `renderOrder`, `renderOrder + 1`, ... (`2 * levels - 1` passes),
  between the lighting pass (0) and `TonemapPass::RENDER_ORDER`.
- Strength is not a bloom option: composite `texture` as a `TonemapPass::Layer`. The upsample
  blend keeps the bright pass's brightness, so strength 1 adds all above-threshold energy back.

```cpp
auto lighting = osgx::PBRLightingPass::create(gbuffer, {.environment=env, .hdrOutput=true});
auto bloom = osgx::Bloom::create(lighting.hdrTexture, {.exposure=2.0f});
// One exposure uniform for both: the bloom threshold follows the image's exposure.
auto tonemap = osgx::TonemapPass::create(
	lighting.hdrTexture, {.exposureUniform=bloom.exposure, .layers={{bloom.texture, 0.3f}}}
);
```

See `examples/osgx-bloom.cpp` for the whole chain with every value in ImGui (and views of the
bloom texture and the HDR input). Python: `osgx.Bloom`, `osgx.Bloom.Options`.

## Namespaces

`osgx::pbr`, `osgx::ibl`, `osgx::shadow`, and `osgx::gbuffer` used to exist as separate C++
namespaces; as of 2026-08-20 every symbol they held lives directly under `osgx::`. The rule: a
namespace exists only for a genuinely separate opt-in subsystem — its own `#include` outside the
`osgx.hpp` umbrella AND its own CMake link target (exactly `debug`/`imgui`/`platform`/`gltf`/
`ktx2`). Everything that compiles unconditionally into `libosgx`
stays flat, no matter how "topic-shaped" it feels — this is also why `picking`/`grid`/
`manipulators`/`shadow`/`gbuffer` never got their own namespace. The `"osgx::pbr"`/`"osgx::ibl"`/
`"osgx::shadow"` catalog names are shader-lib registry tags only — conventional, `#pragma`-
addressable names, unrelated to the C++ namespace.

## `osgx/Version.hpp`

`OSGX_VERSION_MAJOR`/`MINOR`/`PATCH` and the `OSGX_VERSION` string, generated from the CMake
project version. Included by `Core.hpp`, so it's available transitively almost everywhere.
