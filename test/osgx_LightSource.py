import gc
import math

import pytest

import osgx

from OpenSceneGraph import *

ON = osg.StateAttribute.ON
OVERRIDE = osg.StateAttribute.OVERRIDE
PROTECTED = osg.StateAttribute.PROTECTED


def assert_vec_close(a, b, tolerance=1e-5):
	assert all(abs(a[i] - b[i]) < tolerance for i in range(3)), f"{a} != {b}"


def update(root):
	root.accept(osgUtil.UpdateVisitor())


def spot_light():
	return osgx.Light(
		type=osgx.Light.Type.Spot,
		color=osg.Vec3(1.0, 0.5, 0.25),
		intensity=7.0,
		innerConeAngle=0.2,
		outerConeAngle=0.4,
		falloff=osgx.Light.Falloff.Windowed,
		range=12.0,
	)


def lit_root(lights, flags=ON):
	root = osg.Group()

	root.stateSet.attributes.append((lights, flags))

	return root


def test_light_defaults_to_a_white_inverse_square_point_light():
	light = osgx.Light()

	assert light.type == osgx.Light.Type.Point
	assert light.color == osg.Vec3(1.0, 1.0, 1.0)
	assert light.intensity == 1.0
	assert light.innerConeAngle == 0.0
	assert light.outerConeAngle == pytest.approx(math.pi / 4.0)
	assert light.falloff == osgx.Light.Falloff.InverseSquare
	assert light.range == 0.0
	assert light.rangeNear == 0.0


def test_light_keywords_set_only_what_they_name():
	light = osgx.Light(type=osgx.Light.Type.Spot, intensity=40.0, rangeNear=2.0)

	assert light.type == osgx.Light.Type.Spot
	assert light.intensity == 40.0
	assert light.rangeNear == 2.0
	assert light.color == osg.Vec3(1.0, 1.0, 1.0)
	assert light.outerConeAngle == pytest.approx(math.pi / 4.0)


def test_light_unknown_keyword_raises():
	with pytest.raises(TypeError, match=r"^Light\(\) got an unexpected keyword argument 'outerConeAngel'$"):
		osgx.Light(outerConeAngel=0.4)


def test_light_set_set_direction_changes_only_the_direction():
	lights = osgx.LightSet()

	lights.setSpot(0, osg.Vec3(1.0, 2.0, 3.0), osg.Vec3(0.0, 0.0, -1.0), osg.Vec3(1.0, 1.0, 1.0), 5.0, 0.2, 0.4)
	lights.setDirection(0, osg.Vec3(0.0, 1.0, 0.0))

	assert lights.getDirection(0) == osg.Vec3(0.0, 1.0, 0.0)
	assert lights.getPosIntensity(0) == osg.Vec4(1.0, 2.0, 3.0, 5.0)
	assert lights.getType(0) == osgx.Light.Type.Spot


def test_light_set_typed_setters_claim_and_acquire_skips_them():
	lights = osgx.LightSet()

	assert not lights.isClaimed(0)

	lights.setDirectional(0, osg.Vec3(0.0, 0.0, -1.0), osg.Vec3(1.0, 1.0, 1.0), 1.0)
	lights.setEnabled(0, False)

	# Disabled, but still the application's.
	assert lights.isClaimed(0)
	assert lights.acquireIndex() == 1
	assert lights.isClaimed(1)


def test_light_set_release_disables_and_unclaims():
	lights = osgx.LightSet()
	index = lights.acquireIndex()

	lights.setPoint(index, osg.Vec3(), osg.Vec3(1.0, 1.0, 1.0), 1.0)
	lights.releaseIndex(index)

	assert not lights.isClaimed(index)
	assert not lights.getEnabled(index)
	assert lights.acquireIndex() == index


def test_light_set_acquire_returns_none_when_full():
	lights = osgx.LightSet()

	assert [lights.acquireIndex() for _ in range(osgx.MAX_LIGHTS)] == list(range(osgx.MAX_LIGHTS))
	assert lights.acquireIndex() is None


def test_light_source_is_unbound_before_an_update_traversal():
	node = osgx.LightSource(spot_light())

	assert node.getLightSet() is None
	assert node.getIndex() is None


def test_light_source_follows_its_parent_transform():
	lights = osgx.LightSet()
	root = lit_root(lights)
	transform = osg.MatrixTransform()
	node = osgx.LightSource(spot_light())

	# A half turn about X flips the light's local -Z to world +Z under either rotation convention.
	transform.matrix = osg.Matrixd.rotate(math.pi, osg.Vec3d(1.0, 0.0, 0.0)) * osg.Matrixd.translate(1.0, 2.0, 3.0)
	transform.children.append(node)
	root.children.append(transform)

	update(root)

	assert node.getLightSet() is lights
	assert node.getIndex() == 0

	index = node.getIndex()

	assert lights.getType(index) == osgx.Light.Type.Spot
	assert lights.getEnabled(index)
	assert_vec_close(lights.getPosIntensity(index), osg.Vec4(1.0, 2.0, 3.0, 7.0))
	assert_vec_close(lights.getDirection(index), osg.Vec3(0.0, 0.0, 1.0))
	assert lights.getColor(index) == osg.Vec3(1.0, 0.5, 0.25)
	assert lights.getSpotAngles(index).x == pytest.approx(math.cos(0.2))
	assert lights.getSpotAngles(index).y == pytest.approx(math.cos(0.4))
	assert lights.getFalloff(index) == osgx.Light.Falloff.Windowed
	assert lights.getRange(index).y == pytest.approx(12.0)

	transform.matrix = osg.Matrixd.translate(-4.0, 0.0, 0.5)

	update(root)

	assert node.getIndex() == index
	assert_vec_close(lights.getPosIntensity(index), osg.Vec4(-4.0, 0.0, 0.5, 7.0))
	assert_vec_close(lights.getDirection(index), osg.Vec3(0.0, 0.0, -1.0))


def test_light_source_shares_a_light_set_with_hand_configured_lights():
	lights = osgx.LightSet()
	root = lit_root(lights)
	node = osgx.LightSource()

	lights.setDirectional(0, osg.Vec3(0.0, 0.0, -1.0), osg.Vec3(1.0, 1.0, 1.0), 3.0)
	root.children.append(node)

	update(root)

	assert node.getIndex() == 1
	assert lights.getType(0) == osgx.Light.Type.Directional
	assert lights.getType(1) == osgx.Light.Type.Point


def test_light_source_uses_the_nearest_light_set():
	outer = osgx.LightSet()
	inner = osgx.LightSet()
	root = lit_root(outer)
	group = lit_root(inner)
	node = osgx.LightSource()

	group.children.append(node)
	root.children.append(group)

	update(root)

	assert node.getLightSet() is inner
	assert not outer.isClaimed(0)


def test_sibling_branches_resolve_their_own_light_sets():
	# root <- LightSet A
	#   +- plain group        -> LightSource (inherits A)
	#   +- group <- LightSet B -> LightSource (B is nearer, so B)
	outer = osgx.LightSet()
	inner = osgx.LightSet()
	root = lit_root(outer)
	plain = osg.Group()
	scoped = lit_root(inner)
	inheriting = osgx.LightSource(osgx.Light(intensity=2.0))
	overridden = osgx.LightSource(osgx.Light(intensity=3.0))

	plain.children.append(inheriting)
	scoped.children.append(overridden)
	root.children.extend(plain, scoped)

	update(root)

	assert inheriting.getLightSet() is outer
	assert overridden.getLightSet() is inner
	# Each landed at index 0 of its own LightSet; neither leaked into the other.
	assert inheriting.getIndex() == 0 and overridden.getIndex() == 0
	assert outer.getPosIntensity(0).w == 2.0
	assert inner.getPosIntensity(0).w == 3.0
	assert not outer.isClaimed(1)
	assert not inner.isClaimed(1)


def test_light_source_honors_override_and_protected():
	outer = osgx.LightSet()
	inner = osgx.LightSet()
	root = lit_root(outer, ON | OVERRIDE)
	group = lit_root(inner)
	node = osgx.LightSource()

	group.children.append(node)
	root.children.append(group)

	update(root)

	assert node.getLightSet() is outer

	group.stateSet.attributes.append((inner, ON | PROTECTED))

	update(root)

	assert node.getLightSet() is inner
	# Moving to another LightSet releases the old index.
	assert not outer.isClaimed(0)
	assert inner.isClaimed(0)


def test_light_source_explicit_light_set_wins_over_inheritance():
	inherited = osgx.LightSet()
	explicit = osgx.LightSet()
	root = lit_root(inherited)
	node = osgx.LightSource()

	node.setLightSet(explicit)
	root.children.append(node)

	update(root)

	assert node.getLightSet() is explicit
	assert not inherited.isClaimed(0)

	node.setLightSet(None)

	update(root)

	assert node.getLightSet() is inherited
	assert not explicit.isClaimed(0)


def test_light_source_setting_light_reconfigures_its_index():
	lights = osgx.LightSet()
	root = lit_root(lights)
	node = osgx.LightSource()

	root.children.append(node)

	update(root)

	node.light = spot_light()

	assert lights.getType(node.getIndex()) == osgx.Light.Type.Spot
	assert lights.getColor(node.getIndex()) == osg.Vec3(1.0, 0.5, 0.25)


def test_light_source_stays_dark_when_every_index_is_claimed():
	lights = osgx.LightSet()
	root = lit_root(lights)
	node = osgx.LightSource()

	for i in range(osgx.MAX_LIGHTS):
		lights.setPoint(i, osg.Vec3(), osg.Vec3(1.0, 1.0, 1.0), 1.0)

	root.children.append(node)

	update(root)

	assert node.getLightSet() is None
	assert node.getIndex() is None

	# Retried on later traversals: a released index is picked up.
	lights.releaseIndex(2)

	update(root)

	assert node.getLightSet() is lights
	assert node.getIndex() == 2


def test_light_source_destruction_releases_its_index():
	lights = osgx.LightSet()
	root = lit_root(lights)
	node = osgx.LightSource()

	root.children.append(node)

	update(root)

	assert lights.isClaimed(0)

	root.children.remove(node)
	del node
	gc.collect()

	assert not lights.isClaimed(0)
	assert not lights.getEnabled(0)


def test_light_source_directional_writes_only_its_direction():
	lights = osgx.LightSet()
	root = lit_root(lights)
	transform = osg.MatrixTransform()
	light = osgx.Light()

	light.type = osgx.Light.Type.Directional
	light.intensity = 2.5

	transform.matrix = osg.Matrixd.rotate(math.pi, osg.Vec3d(1.0, 0.0, 0.0)) * osg.Matrixd.translate(5.0, 5.0, 5.0)
	transform.children.append(osgx.LightSource(light))
	root.children.append(transform)

	update(root)

	assert lights.getType(0) == osgx.Light.Type.Directional
	assert_vec_close(lights.getDirection(0), osg.Vec3(0.0, 0.0, 1.0))
	assert_vec_close(lights.getPosIntensity(0), osg.Vec4(0.0, 0.0, 0.0, 2.5))
