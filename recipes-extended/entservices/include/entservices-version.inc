# Common version information for entservices plugin recipes, read at runtime with
# "HelperTool <callsign> version" (entservices-helpers).
#
#   tag : PV of the recipe (recipes pin SRCREV to the tag, e.g. SRCREV = "${PV}")
#   sha : commit actually checked out in ${S}, resolved when cmake is configured.
#         Falls back to SRCREV when ${S} is not a git checkout.
#
# The plugin CMake receives -DPLUGIN_VERSION=<tag> and -DBUILD_REFERENCE=<sha>.
# PV must be a plain dotted number (e.g. 2.0.2) as it is stringified in Module.cpp.

ENTSERVICES_BUILD_SHA = "$(git -C ${S} rev-parse HEAD 2>/dev/null || echo ${SRCREV})"

EXTRA_OECMAKE += " \
    -DPLUGIN_VERSION=${PV} \
    -DBUILD_REFERENCE=${ENTSERVICES_BUILD_SHA} \
"
