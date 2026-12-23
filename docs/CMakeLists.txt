# The docs site: Doxygen extracts the public headers' API comments as
# XML, then Sphinx (with Breathe for the API, MyST for the Markdown
# pages) renders the site into ${PROJECT_BINARY_DIR}/docs/html.
#
#   cmake --build --preset dev --target docs
#
# Sphinx runs through `uv run` with the versions pinned in
# docs/requirements.txt, so nothing needs installing beyond uv itself.

find_package(Doxygen REQUIRED)
find_program(COVARRAY_UV uv REQUIRED)

set(DOXYGEN_OUTPUT_DIR ${PROJECT_BINARY_DIR}/docs/doxygen)
configure_file(Doxyfile.in ${PROJECT_BINARY_DIR}/docs/Doxyfile @ONLY)

set(covarray_docs_html ${PROJECT_BINARY_DIR}/docs/html)
add_custom_target(
    docs
    COMMAND ${CMAKE_COMMAND} -E make_directory ${DOXYGEN_OUTPUT_DIR}
    COMMAND Doxygen::doxygen ${PROJECT_BINARY_DIR}/docs/Doxyfile
    COMMAND
        ${CMAKE_COMMAND} -E env
            COVARRAY_DOXYGEN_XML=${DOXYGEN_OUTPUT_DIR}/xml
            COVARRAY_VERSION=${PROJECT_VERSION}
            # Sphinx fails on a LANG naming a locale that isn't installed
            # (as in the dev image); C.UTF-8 always exists.
            LC_ALL=C.UTF-8
        ${COVARRAY_UV} run --no-project --isolated
            --with-requirements ${CMAKE_CURRENT_SOURCE_DIR}/requirements.txt
            sphinx-build -W --keep-going -q -b html
            -d ${PROJECT_BINARY_DIR}/docs/doctrees
            ${CMAKE_CURRENT_SOURCE_DIR} ${covarray_docs_html}
    COMMENT "Building the docs site into ${covarray_docs_html}"
    VERBATIM
)
