cmake_minimum_required(VERSION 3.24)
project(CG_Lab4 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(CG_BUILD_APP "Build the Vulkan application (OFF builds only the scene library)" ON)
option(CG_VALIDATION "Request Vulkan validation layers when available" ON)

add_library(cg_scene src/scene.cpp src/texture.cpp)
target_link_libraries(cg_scene PUBLIC windowscodecs ole32 uuid)
if(MSVC)
    target_compile_options(cg_scene PRIVATE /utf-8)
endif()
target_include_directories(cg_scene PUBLIC src)
if(CG_BUILD_APP)
    find_package(Vulkan REQUIRED COMPONENTS glslc)
    include(FetchContent)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW TRUE)
    FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.9b GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(glfw imgui)
    add_library(cg_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    target_include_directories(cg_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_link_libraries(cg_imgui PUBLIC glfw Vulkan::Vulkan)
    add_executable(CG_Lab4 src/main.cpp)
    target_link_libraries(CG_Lab4 PRIVATE cg_scene cg_imgui)
    target_compile_definitions(CG_Lab4 PRIVATE GLFW_INCLUDE_NONE CG_VALIDATION=$<BOOL:${CG_VALIDATION}>)
    if(MSVC)
        target_compile_options(CG_Lab4 PRIVATE /utf-8 /W4)
        target_compile_options(cg_scene PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(CG_Lab4 PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<0:>")
    foreach(shader figure.vert figure.frag shadow.vert)
        set(out "${CMAKE_BINARY_DIR}/bin/shaders/${shader}.spv")
        add_custom_command(OUTPUT "${out}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
            COMMAND Vulkan::glslc --target-env=vulkan1.3 "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" -o "${out}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" VERBATIM)
        list(APPEND compiled_shaders "${out}")
    endforeach()
    add_custom_target(cg_shaders DEPENDS ${compiled_shaders})
    add_custom_target(cg_assets ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/assets/albedo.png" "${CMAKE_BINARY_DIR}/bin/assets/albedo.png"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/albedo.png" VERBATIM)
    add_dependencies(CG_Lab4 cg_shaders cg_assets)
endif()
