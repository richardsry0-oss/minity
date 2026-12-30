cmake_minimum_required(VERSION 3.22.1)
project(minity CXX C)
set(CMAKE_CXX_STANDARD 17)

set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
add_library(native_app_glue STATIC ${GLUE}/android_native_app_glue.c)
target_include_directories(native_app_glue PUBLIC ${GLUE})

add_library(minity SHARED main.cpp renderer.cpp scene.cpp ui.cpp physics.cpp editor.cpp script.cpp zyo.cpp codeedit.cpp editorui.cpp projects.cpp startscreen.cpp glb.cpp model_import.cpp)
target_link_libraries(minity native_app_glue android EGL GLESv3 log)
set_target_properties(minity PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
