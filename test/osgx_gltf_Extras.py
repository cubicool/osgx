import base64
import json
import struct

import pytest

import osgx

from OpenSceneGraph import *

if not hasattr(osgx, "gltf"):
	pytest.skip("osgx built without OSGX_BUILD_GLTF", allow_module_level=True)

if not hasattr(osg.Node(), "userValues"):
	pytest.skip(
		"OSG.py has no Object.userValues yet (ai/todo-binding-gaps.md in OpenSceneGraph.py)",
		allow_module_level=True,
	)

# One triangle, so the mesh (and with it the material) is actually built.
TRIANGLE = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)

DOCUMENT = {
	"asset": {"version": "2.0"},
	"extras": {"app": "document"},
	"extensionsUsed": ["KHR_lights_punctual", "acme_light"],
	"extensions": {"KHR_lights_punctual": {"lights": [
		{"name": "lamp", "type": "point", "extensions": {"acme_light": {"flicker": 0.25}}},
	]}},
	"scene": 0,
	"scenes": [{"nodes": [0, 1]}],
	"nodes": [
		{"name": "Mesh", "mesh": 0, "extras": {"app": "node", "id": 7}},
		{"name": "Lamp", "extensions": {"KHR_lights_punctual": {"light": 0}}},
	],
	"meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "material": 0}]}],
	"materials": [{"name": "painted", "extras": {"app": "material", "gloss": [1, 2]}}],
	"accessors": [{
		"bufferView": 0,
		"componentType": 5126,
		"count": 3,
		"type": "VEC3",
		"min": [0, 0, 0],
		"max": [1, 1, 0],
	}],
	"bufferViews": [{"buffer": 0, "byteLength": len(TRIANGLE)}],
	"buffers": [{
		"byteLength": len(TRIANGLE),
		"uri": "data:application/octet-stream;base64," + base64.b64encode(TRIANGLE).decode(),
	}],
}


def load(tmp_path, option_string=None):
	path = tmp_path / "extras.gltf"

	path.write_text(json.dumps(DOCUMENT))

	options = None

	if option_string:
		options = osgDB.Options()
		options.optionString = option_string

	model = osgx.gltf.readNodeFile(str(path), StopEvent(), osgx.gltf.AsyncProgress(), options)

	assert model is not None

	return model


def walk(node):
	yield node

	if isinstance(node, osg.Group):
		for child in node.children:
			yield from walk(child)


def named(model, name):
	return next(node for node in walk(model) if node.name == name)


def value(obj, key):
	text = obj.userValues.get(key)

	return None if text is None else json.loads(text)


def materials(model):
	for node in walk(model):
		stateSet = osg.getStateSet(node)

		if stateSet is not None and osg.StateAttribute.CAPABILITY in stateSet.attributes:
			material = stateSet.attributes[osg.StateAttribute.CAPABILITY]

			if isinstance(material, osgx.Material):
				yield material


def test_document_extras_and_extensions_are_on_the_model_root(tmp_path):
	model = load(tmp_path)

	assert value(model, osgx.gltf.EXTRAS_USER_VALUE) == {"app": "document"}
	assert "KHR_lights_punctual" in value(model, osgx.gltf.EXTENSIONS_USER_VALUE)


def test_node_extras_are_on_its_transform(tmp_path):
	mesh = named(load(tmp_path), "Mesh")

	assert value(mesh, osgx.gltf.EXTRAS_USER_VALUE) == {"app": "node", "id": 7}
	assert value(mesh, osgx.gltf.EXTENSIONS_USER_VALUE) is None


def test_light_extensions_are_on_its_light_source(tmp_path):
	lamp = named(load(tmp_path), "lamp")

	assert isinstance(lamp, osgx.LightSource)
	assert value(lamp, osgx.gltf.EXTENSIONS_USER_VALUE) == {"acme_light": {"flicker": 0.25}}


def test_material_extras_are_on_its_osgx_material(tmp_path):
	found = list(materials(load(tmp_path)))

	expected = {"app": "material", "gloss": [1, 2]}

	assert found
	assert all(value(m, osgx.gltf.EXTRAS_USER_VALUE) == expected for m in found)


def test_skip_extras_option_keeps_nothing(tmp_path):
	model = load(tmp_path, "gltfSkipExtras")

	for obj in [*walk(model), *materials(model)]:
		assert value(obj, osgx.gltf.EXTRAS_USER_VALUE) is None
		assert value(obj, osgx.gltf.EXTENSIONS_USER_VALUE) is None
