import re

import osgx
import pytest

# resolveShaderLibs() / registerShaderLibs() behavior, including the corner cases of a line-based
# splicer. Every request is spliced as text, wrapped in an include guard; which copy actually
# compiles is the GLSL preprocessor's decision, so the include-once tests check active() - the
# lines a preprocessor keeps - rather than the raw text. The Library (and its catalog registry)
# lives for the whole test session, so every test registers its own namespace.

@pytest.fixture
def ns(request):
	"""A namespace unique to this test (ns.name); ns(*libs) registers (name[, glslName], source) libs."""

	name = "test::" + request.node.name

	def register(*libs):
		osgx.registerShaderLibs(name, [lib if len(lib) == 3 else (lib[0], "", lib[1]) for lib in libs])

		return name

	register.name = name

	return register

def active(glsl, defines=()):
	"""
	The lines a GLSL preprocessor keeps: comments stripped, then #ifdef/#ifndef/#else/#endif and
	#define evaluated (only the directives these sources use).
	"""

	glsl = re.sub(r"/\*.*?\*/", "", glsl, flags=re.S)
	glsl = re.sub(r"//[^\n]*", "", glsl)
	defined = set(defines)
	branches = []
	kept = []

	for line in glsl.splitlines():
		words = line.split()
		directive = words[0] if words else ""

		if directive in ("#ifdef", "#ifndef"):
			branches.append((words[1] in defined) == (directive == "#ifdef"))

		elif directive == "#else":
			branches[-1] = not branches[-1]

		elif directive == "#endif":
			branches.pop()

		elif not all(branches):
			continue

		elif directive == "#define":
			defined.add(words[1])

		else:
			kept.append(line)

	assert not branches, "unbalanced #if/#endif"

	return "\n".join(kept)

def test_expands_and_keeps_foreign_pragmas(ns):
	name = ns(("a", "A_BODY"))
	resolved = osgx.resolveShaderLibs(f"#pragma import_defines ( FOO )\n#pragma {name} a\n")

	assert "#pragma import_defines ( FOO )" in resolved
	assert "A_BODY" in active(resolved)
	assert f"#pragma {name}" not in resolved

def test_unregistered_namespace_is_left_untouched():
	src = "#pragma test::never_registered a\n"

	assert osgx.resolveShaderLibs(src) == src

def test_guard_wraps_each_library(ns):
	name = ns(("a_lib", "A_BODY"))
	resolved = osgx.resolveShaderLibs(f"#pragma {name} a_lib\n")
	guard = re.search(r"#ifndef (\w+)", resolved).group(1)

	assert guard.startswith("OSGX_LIB_")
	assert "__" not in guard
	assert resolved.index("#ifndef") < resolved.index(f"#define {guard}") < resolved.index("A_BODY")
	assert resolved.index("A_BODY") < resolved.index("#endif")

def test_splices_in_catalog_order_not_request_order(ns):
	name = ns(("a", "A_BODY"), ("b", "B_BODY"))
	resolved = active(osgx.resolveShaderLibs(f"#pragma {name} b,a\n"))

	assert resolved.index("A_BODY") < resolved.index("B_BODY")

def test_include_once_across_pragmas(ns):
	name = ns(("a", "A_BODY"))
	resolved = active(osgx.resolveShaderLibs(f"#pragma {name} a\nmiddle\n#pragma {name} a\n"))

	assert resolved.count("A_BODY") == 1
	assert resolved.index("A_BODY") < resolved.index("middle")

def test_include_once_within_one_list(ns):
	name = ns(("a", "A_BODY"))

	assert active(osgx.resolveShaderLibs(f"#pragma {name} a,a\n")).count("A_BODY") == 1

def test_include_once_diamond(ns):
	name = ns.name

	ns(
		("base", "BASE_BODY"),
		("left", f"#pragma {name} base\nLEFT_BODY"),
		("right", f"#pragma {name} base\nRIGHT_BODY")
	)

	resolved = active(osgx.resolveShaderLibs(f"#pragma {name} left,right\n"))

	assert resolved.count("BASE_BODY") == 1
	assert resolved.index("BASE_BODY") < resolved.index("LEFT_BODY") < resolved.index("RIGHT_BODY")

def test_include_once_nested_then_direct(ns):
	name = ns.name

	ns(("base", "BASE_BODY"), ("lib", f"#pragma {name} base\nLIB_BODY"))

	resolved = active(osgx.resolveShaderLibs(f"#pragma {name} lib\n#pragma {name} base\n"))

	assert resolved.count("BASE_BODY") == 1

def test_include_once_matches_aliases(ns):
	# Names match ignoring case and non-alphanumerics, a leading "osgx_" is dropped, and the
	# glslName is an alias too; every alias shares the library's one guard.
	name = ns(("alpha_lib", "TEST_ALPHA", "ALPHA_BODY"))
	resolved = active(osgx.resolveShaderLibs(
		f"#pragma {name} alpha_lib\n#pragma {name} ALPHALIB\n#pragma {name} test_alpha\n"
		f"#pragma {name} osgx_alpha_lib\n"
	))

	assert resolved.count("ALPHA_BODY") == 1

def test_include_once_is_per_call(ns):
	name = ns(("a", "A_BODY"))

	assert active(osgx.resolveShaderLibs(f"#pragma {name} a\n")).count("A_BODY") == 1
	assert active(osgx.resolveShaderLibs(f"#pragma {name} a\n")).count("A_BODY") == 1

def test_wildcard_after_explicit_request(ns):
	name = ns(("a", "A_BODY"), ("b", "B_BODY"))
	resolved = active(osgx.resolveShaderLibs(f"#pragma {name} a\n#pragma {name} *\n"))

	assert resolved.count("A_BODY") == 1
	assert resolved.count("B_BODY") == 1

@pytest.mark.parametrize("defines", [(), ("X",)])
def test_if_else_branches_each_get_the_library(ns, defines):
	# osgSlug's mask_lib requests osgx::sdf SHAPES in both branches of #ifdef OSGSLUG_WITH_SDF;
	# whichever branch survives must still have it.
	name = ns(("a", "A_BODY"))
	resolved = active(osgx.resolveShaderLibs(
		f"#ifdef X\n#pragma {name} a\n#else\n#pragma {name} a\n#endif\n"
	), defines)

	assert resolved.count("A_BODY") == 1

@pytest.mark.parametrize("defines", [(), ("X",)])
def test_conditional_then_unconditional(ns, defines):
	name = ns(("a", "A_BODY"))
	resolved = active(osgx.resolveShaderLibs(
		f"#ifdef X\n#pragma {name} a\n#endif\n#pragma {name} a\n"
	), defines)

	assert resolved.count("A_BODY") == 1

def test_pragma_inside_block_comment_does_not_count(ns):
	# The commented-out copy is still spliced (as text, inside the comment), guard and all, so the
	# real request after it must still compile.
	name = ns(("a", "A_BODY"))
	resolved = active(osgx.resolveShaderLibs(f"/*\n#pragma {name} a\n*/\n#pragma {name} a\n"))

	assert resolved.count("A_BODY") == 1

def test_self_include_raises(ns):
	name = ns.name

	ns(("a", f"#pragma {name} a"))

	with pytest.raises(RuntimeError, match="pulls itself in"):
		osgx.resolveShaderLibs(f"#pragma {name} a\n")

def test_indirect_cycle_raises(ns):
	name = ns.name

	ns(("a", f"#pragma {name} b"), ("b", f"#pragma {name} a"))

	with pytest.raises(RuntimeError, match="pulls itself in"):
		osgx.resolveShaderLibs(f"#pragma {name} a\n")

def test_unknown_lib_raises(ns):
	name = ns(("a", "A_BODY"))

	with pytest.raises(RuntimeError, match="unknown"):
		osgx.resolveShaderLibs(f"#pragma {name} a,nope\n")

def test_empty_pragma_raises(ns):
	name = ns(("a", "A_BODY"))

	with pytest.raises(RuntimeError, match="empty"):
		osgx.resolveShaderLibs(f"#pragma {name}\n")

def test_whitespace_case_and_trailing_comment(ns):
	name = ns(("a", "A_BODY"), ("b", "B_BODY"))
	resolved = osgx.resolveShaderLibs(f"\t  #PRAGMA {name.upper()}  a , b // pulls both\n")

	assert "A_BODY" in active(resolved)
	assert "B_BODY" in active(resolved)
	assert "pulls both" not in resolved

def test_pragma_mid_line_is_not_expanded(ns):
	name = ns(("a", "A_BODY"))
	src = f"foo(); #pragma {name} a\n"

	assert osgx.resolveShaderLibs(src) == src

def test_crlf_line_endings_are_kept(ns):
	name = ns(("a", "A_BODY"))
	resolved = osgx.resolveShaderLibs(f"first\r\n#pragma {name} a\r\nlast\r\n")

	assert resolved.startswith("first\r\n")
	assert resolved.endswith("#endif\r\nlast\r\n")
	assert "A_BODY" in active(resolved)

def test_reregistering_identical_is_noop_and_conflict_raises(ns):
	name = ns(("a", "A_BODY"))

	ns(("a", "A_BODY"))

	with pytest.raises(RuntimeError, match="conflicting"):
		ns(("a", "OTHER_BODY"))

	assert "A_BODY" in osgx.resolveShaderLibs(f"#pragma {name} a\n")
