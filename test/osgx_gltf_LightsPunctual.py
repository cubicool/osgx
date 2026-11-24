import json
import math

import pytest

import osgx

from OpenSceneGraph import *

if not hasattr(osgx, "gltf"):
	pytest.skip("osgx built without OSGX_BUILD_GLTF", allow_module_level=True)

HALF = math.sqrt(0.5)

# glTF is Y-up; the loader rotates to Z-up, where glTF (x, y, z) is OSG (x, -z, y). A light shines
# down its node's local -Z, which is glTF's default and OSG's +Y.
DOCUMENT = {
	"asset": {"version": "2.0"},
	"extensionsUsed": ["KHR_lights_punctual"],
	"extensions": {"KHR_lights_punctual": {"lights": [
		{"name": "lamp", "type": "point", "color": [1.0, 0.5, 0.25], "intensity": 10.0, "range": 5.0},
		{
			"name": "spot",
			"type": "spot",
			"intensity": 20.0,
			"spot": {"innerConeAngle": 0.25, "outerConeAngle": 0.5},
		},
		{"name": "sun", "type": "directional", "intensity": 3.0},
	]}},
	"scene": 0,
	"scenes": [{"nodes": [0, 1, 2]}],
	"nodes": [
		{"name": "Lamp", "translation": [1.0, 2.0, 3.0], "extensions": {"KHR_lights_punctual": {"light": 0}}},
		{"name": "Spot", "translation": [0.0, 4.0, 0.0], "extensions": {"KHR_lights_punctual": {"light": 1}}},
		# -90 degrees about X: local -Z turns to glTF -Y, straight down (OSG -Z).
		{
			"name": "Sun",
			"rotation": [-HALF, 0.0, 0.0, HALF],
			"extensions": {"KHR_lights_punctual": {"light": 2}},
		},
	],
}


def assert_vec_close(a, b, tolerance=1e-5):
	assert all(abs(a[i] - b[i]) < tolerance for i in range(3)), f"{a} != {b}"


def light_sources(node):
	if isinstance(node, osgx.LightSource):
		yield node

	if isinstance(node, osg.Group):
		for child in node.children:
			yield from light_sources(child)


def load(tmp_path, document, option_string=None):
	path = tmp_path / "lights.gltf"

	path.write_text(json.dumps(document))

	options = None

	if option_string:
		options = osgDB.Options()
		options.optionString = option_string

	model = osgx.gltf.readNodeFile(str(path), StopEvent(), osgx.gltf.AsyncProgress(), options)

	assert model is not None

	return model


def update_under(model, lights=None, flags=osg.StateAttribute.ON):
	"""Puts `model` under a new root (holding `lights`, if given) and runs one update traversal."""

	root = osg.Group()

	if lights is not None:
		root.stateSet.attributes.append((lights, flags))

	root.children.append(model)
	root.accept(osgUtil.UpdateVisitor())

	return {node.name: node for node in light_sources(model)}


@pytest.fixture
def lit_model(tmp_path):
	nodes = update_under(load(tmp_path, DOCUMENT))

	return nodes["lamp"].getLightSet(), nodes


def test_loader_creates_a_light_source_per_light(lit_model):
	lights, nodes = lit_model

	assert sorted(nodes) == ["lamp", "spot", "sun"]
	assert sorted(node.getIndex() for node in nodes.values()) == [0, 1, 2]


def test_loader_adds_a_light_set_when_the_file_has_lights(lit_model):
	lights, nodes = lit_model

	# No LightSet above the model: the LightSources found the one the loader put on its root.
	assert isinstance(lights, osgx.LightSet)
	assert all(node.getLightSet() is lights for node in nodes.values())


def test_loader_adds_no_light_set_without_lights(tmp_path):
	document = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{}]}
	model = load(tmp_path, document)
	probe = osgx.LightSource()

	# A LightSource placed in the model only finds a LightSet if the loader added one.
	model.children.append(probe)
	update_under(model)

	assert probe.getLightSet() is None


def test_application_light_set_with_override_wins(tmp_path):
	application = osgx.LightSet()
	flags = osg.StateAttribute.ON | osg.StateAttribute.OVERRIDE
	nodes = update_under(load(tmp_path, DOCUMENT), application, flags)

	assert all(node.getLightSet() is application for node in nodes.values())


def test_skip_light_set_option_leaves_the_application_light_set(tmp_path):
	application = osgx.LightSet()
	nodes = update_under(load(tmp_path, DOCUMENT, "gltfSkipLightSet"), application)

	assert all(node.getLightSet() is application for node in nodes.values())


def test_point_light_with_range_is_windowed(lit_model):
	lights, nodes = lit_model
	index = nodes["lamp"].getIndex()

	assert lights.getType(index) == osgx.Light.Type.Point
	assert lights.getColor(index) == osg.Vec3(1.0, 0.5, 0.25)
	assert_vec_close(lights.getPosIntensity(index), osg.Vec4(1.0, -3.0, 2.0, 10.0))
	assert lights.getPosIntensity(index).w == pytest.approx(10.0)
	assert lights.getFalloff(index) == osgx.Light.Falloff.Windowed
	assert lights.getRange(index).y == pytest.approx(5.0)


def test_spot_light_without_range_is_inverse_square(lit_model):
	lights, nodes = lit_model
	index = nodes["spot"].getIndex()

	assert lights.getType(index) == osgx.Light.Type.Spot
	assert lights.getColor(index) == osg.Vec3(1.0, 1.0, 1.0)
	assert_vec_close(lights.getPosIntensity(index), osg.Vec4(0.0, 0.0, 4.0, 20.0))
	assert_vec_close(lights.getDirection(index), osg.Vec3(0.0, 1.0, 0.0))
	assert lights.getSpotAngles(index).x == pytest.approx(math.cos(0.25))
	assert lights.getSpotAngles(index).y == pytest.approx(math.cos(0.5))
	assert lights.getFalloff(index) == osgx.Light.Falloff.InverseSquare


def test_directional_light_follows_its_node_rotation(lit_model):
	lights, nodes = lit_model
	index = nodes["sun"].getIndex()

	assert lights.getType(index) == osgx.Light.Type.Directional
	assert lights.getPosIntensity(index).w == pytest.approx(3.0)
	assert_vec_close(lights.getDirection(index), osg.Vec3(0.0, 0.0, -1.0))
