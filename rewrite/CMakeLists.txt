if(NOT EXISTS "${RIME_SOURCE_DIR}/src/rime/lever/schema_deployment.h")
  message(FATAL_ERROR "The rewrite plugin requires the schema deployment interface from rime/librime#1315.")
endif()

add_library(rime-rewrite-objs OBJECT
  src/rewrite_module.cc
  src/rewrite_deployment.cc
  src/rewrite_compiler.cc
  src/rewrite_preset.cc
  src/rewrite_stage.cc
  src/rewrite_store.cc
  src/rewriter.cc
  src/resource_path.cc
)
target_link_libraries(rime-rewrite-objs PRIVATE rime-build-options)
set_target_properties(rime-rewrite-objs PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(plugin_name rime-rewrite PARENT_SCOPE)
set(plugin_objs $<TARGET_OBJECTS:rime-rewrite-objs> PARENT_SCOPE)
set(plugin_deps ${rime_library} PARENT_SCOPE)
set(plugin_modules rewrite PARENT_SCOPE)
set(plugin_deployer_modules rewrite PARENT_SCOPE)
