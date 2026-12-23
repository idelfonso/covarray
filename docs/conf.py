"""Sphinx configuration for the covarray docs site.

Built by the `docs` CMake target (docs/CMakeLists.txt), which runs
Doxygen first and passes its XML directory in as COVARRAY_DOXYGEN_XML.
"""

import os

project = "covarray"
author = "covarray contributors"
release = os.environ.get("COVARRAY_VERSION", "")
version = release

extensions = ["breathe", "myst_parser"]

breathe_projects = {"covarray": os.environ.get("COVARRAY_DOXYGEN_XML", "")}
breathe_default_project = "covarray"
breathe_default_members = ("members",)

# The Markdown pages under docs/ are written for GitHub, which links them
# by file name; MyST resolves those links to the rendered pages.
myst_heading_anchors = 3
source_suffix = {".rst": "restructuredtext", ".md": "markdown"}

# docs/ also holds files that aren't pages of this site.
exclude_patterns = ["_build", "requirements.*", "Doxyfile.in", "CMakeLists.txt"]

html_theme = "furo"
html_title = f"covarray {release}"

# Every `doxygenfile` in api.md declares namespace `covarray` again,
# which Sphinx's C++ domain reports as a duplicate; that's the only
# duplicate Breathe produces here.
suppress_warnings = ["duplicate_declaration.cpp"]
