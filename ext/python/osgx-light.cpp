#include "osgx-python.hpp"
#include "osgx/Light.hpp"

OSGX_DISABLE_WARNINGS

#include <osg/Shader>
#include <osg/StateAttribute>

OSGX_ENABLE_WARNINGS

namespace osgx_python {

void bind_light(py::module_& m) {
	m.attr("POINT_LIGHT_RADIANCE") = osgx::POINT_LIGHT_RADIANCE;
	m.attr("LIGHT_UNIFORMS") = osgx::LIGHT_UNIFORMS;
	m.attr("DIRECTIONAL_LIGHT_RADIANCE") = osgx::DIRECTIONAL_LIGHT_RADIANCE;
	m.attr("SPOT_LIGHT_RADIANCE") = osgx::SPOT_LIGHT_RADIANCE;
	m.attr("LIGHT_SAMPLE") = osgx::LIGHT_SAMPLE;
	m.attr("SPHERE_LIGHT_SPECULAR") = osgx::SPHERE_LIGHT_SPECULAR;
	m.attr("MAX_LIGHTS") = osgx::MAX_LIGHTS;
	m.attr("LIGHT_STRUCT_FLOATS") = osgx::LIGHT_STRUCT_FLOATS;
	m.attr("DIRECT_LIGHTING_DECL") = osgx::DIRECT_LIGHTING_DECL;
	m.attr("DIRECT_LIGHTING_HOOK_DEFAULT") = osgx::DIRECT_LIGHTING_HOOK_DEFAULT;

	// Assembles the osgx_DirectLighting() CONTRACT's default definition as a standalone FRAGMENT
	// osg::Shader, ready to add()/append() onto an osg::Program alongside a consumer's own
	// fragment shader (which only needs DIRECT_LIGHTING_DECL spliced in via #pragma osgx::light,
	// plus a call site) - so a Python caller doesn't have to hand-assemble
	// osg.Shader(osg.Shader.FRAGMENT, osgx.resolveShaderLibs(osgx.light.DIRECT_LIGHTING_HOOK_DEFAULT))
	// itself. See Light.hpp's DIRECT_LIGHTING_DECL/DIRECT_LIGHTING_HOOK_DEFAULT comment for the full
	// rationale.
	m.def(
		"makeDirectLightingHookShader",
		[]() {
			auto* shader = new osg::Shader(
				osg::Shader::FRAGMENT,
				osgx::resolveShaderLibs(std::string(osgx::DIRECT_LIGHTING_HOOK_DEFAULT))
			);

			// No Program exists yet at this call site (unlike applyHooks(), which knows
			// program->getName() and can prefix with it) - a bare role name is the best this
			// convenience function can do on its own; a caller with more context is always free
			// to overwrite shader.name afterward. See osgx::applyHooks()'s own naming (Shader.cpp)
			// for the "<programName>.<role>" convention this deliberately matches the tail of.
			shader->setName("directLightingHook");

			return osg::ref_ptr<osg::Shader>(shader);
		},
		"Builds the osgx_DirectLighting() CONTRACT's default-definition FRAGMENT shader object - "
		"add it to a Program alongside a consumer fragment shader that only declares "
		"DIRECT_LIGHTING_DECL plus a call site."
	);

	py::class_<osgx::OrbitLightRig::Orbit>(
		m,
		"Orbit",
		"One light's orbit parameters for OrbitLightRig: radius/height around `center`, angular "
		"speed and phase offset, and a per-orbit intensity scale."
	)
		.def(
			py::init([](float radius, float height, float speed, float phase, float intensity) {
				return osgx::OrbitLightRig::Orbit{radius, height, speed, phase, intensity};
			}),
			"radius"_a=0.5f,
			"height"_a=0.5f,
			"speed"_a=0.5f,
			"phase"_a=0.0f,
			"intensity"_a=1.0f,
			"Constructs one orbit's parameters."
		)
		.def_readwrite("radius", &osgx::OrbitLightRig::Orbit::radius, "Orbit radius around `center`, in world units.")
		.def_readwrite("height", &osgx::OrbitLightRig::Orbit::height, "Height above `center`, in world units.")
		.def_readwrite("speed", &osgx::OrbitLightRig::Orbit::speed, "Angular speed, in radians per second.")
		.def_readwrite("phase", &osgx::OrbitLightRig::Orbit::phase, "Starting angular phase offset, in radians.")
		.def_readwrite("intensity", &osgx::OrbitLightRig::Orbit::intensity, "Per-orbit intensity scale.")
	;

	py::enum_<osgx::LightType>(
		m,
		"LightType",
		"Selects the radiance function LightSet's per-light `type` field picks in the fragment "
		"shader loop. No Sphere member: a sphere light is a Point or Spot light with a nonzero "
		"sourceRadius, not a fourth type."
	)
		.value("Point", osgx::LightType::Point)
		.value("Directional", osgx::LightType::Directional)
		.value("Spot", osgx::LightType::Spot)
	;

	py::enum_<osgx::LightFalloff>(
		m,
		"LightFalloff",
		"How a point/spot light's intensity falls off with distance. InverseSquare: 1/d^2, no "
		"cutoff (the default). Windowed: 1/d^2 times KHR_lights_punctual's window, zero at "
		"range. Linear: full intensity inside rangeNear, linear fade to zero at range, no 1/d^2 "
		"(classic attenuation start/end, e.g. SC2 M3 lights)."
	)
		.value("InverseSquare", osgx::LightFalloff::InverseSquare)
		.value("Windowed", osgx::LightFalloff::Windowed)
		.value("Linear", osgx::LightFalloff::Linear)
	;

	py::class_<osgx::LightSet, osg::StateAttribute, osg::ref_ptr<osgx::LightSet>>(
		m,
		"LightSet",
		"A real osg.StateAttribute owning up to MAX_LIGHTS direct lights in one std140 uniform "
		"block plus their count uniform. Attach with setAttributeAndModes() on an "
		"ancestor StateSet and every lit subgraph beneath it inherits the same lights. "
		"OrbitLightRig can animate a subset of an attached LightSet's lights on top of this."
	)
		.def(py::init<>(), "Constructs a LightSet with 0 active lights; valid to attach immediately.")
		.def("valid", &osgx::LightSet::valid, "True if this LightSet still has its buffer binding and count uniform.")
		.def(
			"setPoint",
			&osgx::LightSet::setPoint,
			"index"_a,
			"position"_a,
			"color"_a,
			"intensity"_a,
			"sourceRadius"_a=0.0f,
			"Configures light `index` as a point light and enables it. `sourceRadius` > 0 widens "
			"its specular highlight to read as a physical sphere light; falloff/diffuse are unchanged."
		)
		.def(
			"setDirectional", &osgx::LightSet::setDirectional, "index"_a, "direction"_a, "color"_a, "intensity"_a,
			"Configures light `index` as a directional light and enables it. `direction` is the "
			"ray travel direction (KHR_lights_punctual convention), e.g. (0, 0, -1) for straight "
			"down in a Z-up world."
		)
		.def(
			"setSpot",
			&osgx::LightSet::setSpot,
			"index"_a,
			"position"_a,
			"direction"_a,
			"color"_a,
			"intensity"_a,
			"innerConeAngle"_a,
			"outerConeAngle"_a,
			"sourceRadius"_a=0.0f,
			"Configures light `index` as a spot light and enables it. Cone angles are in radians "
			"(KHR_lights_punctual convention); `sourceRadius` > 0 widens its specular highlight, "
			"same as setPoint()."
		)
		.def(
			"setEnabled", &osgx::LightSet::setEnabled, "index"_a, "enabled"_a,
			"Enables or disables an already-configured light without changing its data."
		)
		.def(
			"setFalloff",
			&osgx::LightSet::setFalloff,
			"index"_a,
			"falloff"_a,
			"range"_a=0.0f,
			"rangeNear"_a=0.0f,
			"Sets light `index`'s LightFalloff, leaving everything else untouched. Windowed/Linear "
			"need range > 0 and 0 <= rangeNear <= range (ValueError otherwise). setPoint()/setSpot()/"
			"setDirectional() reset a light to InverseSquare."
		)
		.def(
			"setPosition", &osgx::LightSet::setPosition, "index"_a, "position"_a, "intensity"_a,
			"Sets only light `index`'s position/intensity, leaving color/type/direction/"
			"spotAngles/sourceRadius untouched - the primitive OrbitLightRig uses to animate an "
			"already-configured light every frame."
		)
		.def("getPosIntensity", &osgx::LightSet::getPosIntensity, "index"_a, "Returns light `index`'s (position.xyz, intensity.w).")
		.def("getColor", &osgx::LightSet::getColor, "index"_a, "Returns light `index`'s color.")
		.def(
			"getType",
			static_cast<osgx::LightType (osgx::LightSet::*)(std::size_t) const>(
				&osgx::LightSet::getType
			),
			"index"_a,
			"Returns light `index`'s LightType."
		)
		.def("getEnabled", &osgx::LightSet::getEnabled, "index"_a, "Returns whether light `index` is currently enabled.")
		.def("getDirection", &osgx::LightSet::getDirection, "index"_a, "Returns light `index`'s ray travel direction.")
		.def("getSpotAngles", &osgx::LightSet::getSpotAngles, "index"_a, "Returns light `index`'s (cos(inner), cos(outer)) cone angles.")
		.def("getSourceRadius", &osgx::LightSet::getSourceRadius, "index"_a, "Returns light `index`'s physical source radius (0 = ideal point/spot).")
		.def("getFalloff", &osgx::LightSet::getFalloff, "index"_a, "Returns light `index`'s LightFalloff.")
		.def("getRange", &osgx::LightSet::getRange, "index"_a, "Returns light `index`'s (rangeNear, range).")
	;

	py::class_<
		osgx::OrbitLightRig,
		osg::NodeCallback,
		osg::ref_ptr<osgx::OrbitLightRig>
	>(
		m,
		"OrbitLightRig",
		"Animates a handful of point lights orbiting a center point, writing world-space "
		"position+intensity into an attached LightSet's posIntensity field every update "
		"traversal. `lights` must already have at least len(orbits) lights configured via "
		"setPoint()/setSpot() for their color/type/etc. - this callback only ever touches "
		"position/intensity."
	)
		.def(py::init<>(), "Constructs a rig with the default three-orbit badge-lighting setup; set `lights` before use.")
		.def_readwrite("lights", &osgx::OrbitLightRig::lights, "The LightSet this rig animates.")
		.def_readwrite("center", &osgx::OrbitLightRig::center, "World-space center every orbit revolves around.")
		.def_readwrite("intensity", &osgx::OrbitLightRig::intensity, "Global intensity scale applied on top of each Orbit's own intensity.")
		.def_readwrite("orbits", &osgx::OrbitLightRig::orbits, "The list of Orbit parameters, one per animated light.")
	;

	py::class_<
		osgx::FlickerLightRig,
		osg::NodeCallback,
		osg::ref_ptr<osgx::FlickerLightRig>
	>(
		m,
		"FlickerLightRig",
		"Animates one light's INTENSITY with a torch/campfire-style flicker - layered sine waves at "
		"incommensurate frequencies/phases, written via LightSet.setPosition() (position is read "
		"back first and passed through unchanged, so this composes cleanly with a light something "
		"else is also driving). `index` must already be configured via setPoint()/setSpot()/"
		"setDirectional() - this callback only ever touches intensity."
	)
		.def(py::init<>(), "Constructs a rig with default amplitude/speed; set `lights` before use.")
		.def_readwrite("lights", &osgx::FlickerLightRig::lights, "The LightSet this rig animates.")
		.def_readwrite("index", &osgx::FlickerLightRig::index, "Which osgx_lights[] index to flicker.")
		.def_readwrite("baseIntensity", &osgx::FlickerLightRig::baseIntensity, "The steady-state intensity the flicker oscillates around.")
		.def_readwrite("amplitude", &osgx::FlickerLightRig::amplitude, "+/- fraction of baseIntensity the flicker swings.")
		.def_readwrite("speed", &osgx::FlickerLightRig::speed, "Overall flicker rate multiplier.")
	;
}

}
