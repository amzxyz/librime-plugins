add_library(rime-user-predict-objs OBJECT
  src/user_predict_module.cc
  src/predict_session.cc
  src/predict_history.cc
)
target_link_libraries(rime-user-predict-objs PRIVATE rime-build-options)
set_target_properties(rime-user-predict-objs PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(plugin_name rime-user-predict PARENT_SCOPE)
set(plugin_objs $<TARGET_OBJECTS:rime-user-predict-objs> PARENT_SCOPE)
set(plugin_deps ${rime_library} PARENT_SCOPE)
set(plugin_modules user_predict PARENT_SCOPE)
