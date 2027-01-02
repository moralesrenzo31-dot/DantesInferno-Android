cmake_minimum_required(VERSION 3.22.1)
project(dantes_inferno LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT MSVC AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    add_compile_options(-mssse3 -msse4.1)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/cmake/rexglue")
    list(PREPEND CMAKE_FIND_ROOT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk")
    list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk")
    set(rexglue_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/cmake/rexglue" CACHE PATH "" FORCE)
    set(REXSDK_DIR "" CACHE PATH "" FORCE)
endif()

include(generated/rexglue.cmake)

if(TARGET rex::rexglue)
    if(CMAKE_HOST_WIN32)
        set_target_properties(rex::rexglue PROPERTIES
            IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/tools/win_true.cmd"
        )
    else()
        set_target_properties(rex::rexglue PROPERTIES
            IMPORTED_LOCATION "/usr/bin/true"
        )
    endif()
endif()
set(CMAKE_MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo Release "")

if(REXSDK_DIR)
    # The generated depfile only tracks the manifest and XEX. Track the ARM VMX
    # backend too so stale scalar code cannot survive an SDK/codegen update.
    add_custom_command(
        OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/generated/default/codegen.build.stamp"
        APPEND
        DEPENDS
            "${REXSDK_DIR}/src/codegen/builders/vector.cpp"
            "${REXSDK_DIR}/include/rex/ppc/intrinsics.h"
    )
endif()

set(DANTESINFERNO_SOURCES
    src/main.cpp
    src/dantes_iso_installer.cpp
)

if(ANDROID)
    if(NOT DEFINED CMAKE_ANDROID_ARCH_ABI AND DEFINED ANDROID_ABI)
        set(CMAKE_ANDROID_ARCH_ABI ${ANDROID_ABI})
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/libadrenotools/CMakeLists.txt")
        add_subdirectory(thirdparty/libadrenotools)
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/default/sources.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/generated/default/sources.cmake")

        # Base only. Redirect a failed queue allocation to its original
        # unlock/error exit. Keep the generated sources and TU2 untouched.
        set(queue_unit "${CMAKE_CURRENT_SOURCE_DIR}/generated/default/dantes_inferno_recomp.110.cpp")
        set(queue_fixed "${CMAKE_CURRENT_BINARY_DIR}/base_fixed/dantes_inferno_recomp.110.cpp")
        list(FIND GENERATED_SOURCES "${queue_unit}" queue_idx)
        if(queue_idx LESS 0)
            message(FATAL_ERROR "Base queue guard needs review after code generation")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${queue_unit}")
        file(READ "${queue_unit}" queue_code)
        set(null_branch "if (ctx.cr0.eq) goto loc_823B4B14;")
        string(FIND "${queue_code}" "${null_branch}" branch_pos)
        string(FIND "${queue_code}" "${null_branch}" last_branch REVERSE)
        string(FIND "${queue_code}" "ctx.lr = 0x823B4AE0;" alloc_pos)
        string(FIND "${queue_code}" "loc_823B4C28:" exit_pos)
        string(FIND "${queue_code}" "ctx.lr = 0x823B4C3C;" unlock_pos)
        math(EXPR delta "${branch_pos} - ${alloc_pos}")
        math(EXPR tail "${unlock_pos} - ${exit_pos}")
        if(alloc_pos LESS 0 OR NOT branch_pos EQUAL last_branch OR
           delta LESS 1 OR delta GREATER 300 OR NOT exit_pos GREATER branch_pos OR
           tail LESS 1 OR tail GREATER 600)
            message(FATAL_ERROR "Unexpected Base allocator or cleanup path at 823B4AE0")
        endif()
        string(REPLACE "${null_branch}" "if (ctx.cr0.eq) goto loc_823B4C28;"
               queue_code "${queue_code}")
        file(CONFIGURE OUTPUT "${queue_fixed}" CONTENT "@queue_code@" @ONLY)
        unset(queue_code)
        list(REMOVE_AT GENERATED_SOURCES ${queue_idx})
        list(INSERT GENERATED_SOURCES ${queue_idx} "${queue_fixed}")
    endif()

    set(DANTES_ANDROID_SOURCES
        src/dantes_driver.cpp
        src/dantes_main_android.cpp
        src/dantes_iso_installer.cpp
        src/rex_app.cpp
        src/base_runtime_hooks.cpp
        ${GENERATED_SOURCES}
    )

    option(DANTESINFERNO_NATIVE_RENDERER "Build native DiligentCore/Vulkan renderer (experimental)" ON)
    if(DANTESINFERNO_NATIVE_RENDERER AND
       EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/CMakeLists.txt" AND
       EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/src/graphics/pipeline/shader/spirv_translator.cpp")
        set(DILIGENT_NO_HLSL ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_GLSLANG ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_DIRECT3D11 ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_DIRECT3D12 ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_OPENGL ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_METAL ON CACHE BOOL "" FORCE)
        set(DILIGENT_NO_WEBGPU ON CACHE BOOL "" FORCE)
        set(DILIGENT_INSTALL_CORE OFF CACHE BOOL "" FORCE)
        set(DILIGENT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core"
                         "${CMAKE_BINARY_DIR}/diligent-core" EXCLUDE_FROM_ALL)

        set(REXSRC "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src")
        # Use a private copy of two translator units. Other targets and the
        # stock Xenos runtime continue to use the SDK as installed.
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(scale_script "${CMAKE_CURRENT_SOURCE_DIR}/tools/android_small_targets.py")
        set(scale_source "${REXSRC}/src/graphics/pipeline/shader")
        set(scale_out "${CMAKE_CURRENT_BINARY_DIR}/small_targets")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${scale_script}" "${scale_source}/spirv_translator.cpp"
            "${scale_source}/spirv_translator_fetch.cpp")
        execute_process(COMMAND "${Python3_EXECUTABLE}" "${scale_script}"
                        "${scale_source}" "${scale_out}" COMMAND_ERROR_IS_FATAL ANY)
        set(DANTE_SHADER_XLATE_SOURCES
            ${REXSRC}/src/graphics/flags.cpp
            ${REXSRC}/src/graphics/register_file.cpp
            ${REXSRC}/src/graphics/registers.cpp
            ${REXSRC}/src/graphics/sampler_info.cpp
            ${REXSRC}/src/graphics/format/ucode.cpp
            ${REXSRC}/src/graphics/util/draw.cpp
            ${REXSRC}/src/graphics/pipeline/shader/shader.cpp
            ${REXSRC}/src/graphics/pipeline/shader/interpreter.cpp
            ${REXSRC}/src/graphics/pipeline/shader/translator.cpp
            ${REXSRC}/src/graphics/pipeline/shader/translator_disasm.cpp
            ${REXSRC}/src/graphics/pipeline/shader/spirv_builder.cpp
            ${REXSRC}/src/graphics/pipeline/shader/spirv.cpp
            "${scale_out}/spirv_translator.cpp"
            ${REXSRC}/src/graphics/pipeline/shader/spirv_translator_alu.cpp
            "${scale_out}/spirv_translator_fetch.cpp"
            ${REXSRC}/src/graphics/pipeline/shader/spirv_translator_memexport.cpp
            ${REXSRC}/src/graphics/pipeline/shader/spirv_translator_rb.cpp
        )
        # Empty glyph icon table (Android uses custom touch HUD)
        set(GLYPH_ICON_SOURCE "${CMAKE_BINARY_DIR}/generated_glyphs/glyph_icons.cpp")
        file(CONFIGURE OUTPUT "${GLYPH_ICON_SOURCE}" @ONLY CONTENT
"#include <cstddef>
namespace renderer {
struct GlyphIconFile { const char* name; const unsigned char* data; size_t size; };
extern const GlyphIconFile kGlyphIconFiles[] = { {nullptr, nullptr, 0} };
extern const size_t kGlyphIconFileCount = 0;
}
")
        # Android #18: fixed renderer shaders are identical across devices.
        # Build once for Base + TU2 instead of running glslang on the phone.
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        file(GLOB DANTE_SHADER_TOOLS "${CMAKE_ANDROID_NDK}/shader-tools/*")
        find_program(DANTE_GLSLC glslc HINTS ${DANTE_SHADER_TOOLS}
                     NO_CMAKE_FIND_ROOT_PATH REQUIRED)
        set(DANTE_FIXED_SHADERS "${CMAKE_CURRENT_BINARY_DIR}/fixed/android_fixed_shaders.inc")
        add_custom_command(OUTPUT "${DANTE_FIXED_SHADERS}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/android_fixed_shaders.py"
                    "${DANTE_GLSLC}" "${DANTE_FIXED_SHADERS}"
            DEPENDS tools/android_fixed_shaders.py "${DANTE_GLSLC}"
                    src/renderer/vulkan_device.cpp src/renderer/ui_overlay.cpp
                    src/renderer/renderer.cpp src/renderer/smaa_pass.cpp src/renderer/smaa_hlsl_embed.inc
            VERBATIM)
        set_property(SOURCE src/renderer/vulkan_device.cpp APPEND PROPERTY
                     INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/fixed")
        set_property(SOURCE src/renderer/vulkan_device.cpp APPEND PROPERTY
                     OBJECT_DEPENDS "${DANTE_FIXED_SHADERS}")
        set(DANTE_RENDERER_SOURCES
            src/renderer/renderer.cpp
            src/renderer/draw_renderer.cpp
            src/renderer/pipeline_storage.cpp
            src/renderer/png_dump.cpp
            src/renderer/button_glyphs.cpp
            src/renderer/shader_cache.cpp
            src/renderer/smaa_pass.cpp
            src/renderer/texture_cache.cpp
            src/renderer/mod_loader.cpp
            src/renderer/thread_cpu.cpp
            src/renderer/renderer_config.cpp
            src/renderer/ui_overlay.cpp
            src/renderer/vulkan_device.cpp
            src/renderer/guest_gpu_state.cpp
            src/renderer/renderdoc_capture.cpp
            src/renderer/state_verifier.cpp
            src/renderer/d3d_hooks.cpp
            ${DANTE_SHADER_XLATE_SOURCES}
            ${REXSRC}/thirdparty/glslang/StandAlone/ResourceLimits.cpp
            ${GLYPH_ICON_SOURCE}
        )
        list(APPEND DANTES_ANDROID_SOURCES ${DANTE_RENDERER_SOURCES})
        set(DANTE_NATIVE_ENABLED TRUE)
    else()
        set(DANTE_NATIVE_ENABLED FALSE)
    endif()

    add_library(dantes_inferno SHARED ${DANTES_ANDROID_SOURCES})
    target_compile_definitions(dantes_inferno PRIVATE
        REXGLUE_BUILD_CONFIG="Release"
        __ANDROID__
    )
    if(DANTE_NATIVE_ENABLED)
        target_compile_definitions(dantes_inferno PRIVATE
            DANTESINFERNO_NATIVE_RENDERER
            PLATFORM_ANDROID=1
        )
        # Put rexglue-sdk-src's exact glslang + spirv-headers BEFORE diligent-core's
        # so spirv_builder.cpp / spirv_translator*.cpp match libglslangrd.a ABI.
        target_include_directories(dantes_inferno BEFORE PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/glslang"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/glslang/StandAlone"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/spirv-headers/include"
        )
        target_include_directories(dantes_inferno PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/renderer"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics/GraphicsEngine/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics/GraphicsEngineVulkan/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Platforms/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Platforms/Android/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Primitives/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Common/interface"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/ThirdParty/Vulkan-Headers/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/ThirdParty/xxHash"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src"
        )
        target_link_libraries(dantes_inferno PRIVATE
            Diligent-GraphicsEngineVk-static
            Diligent-GraphicsTools
            Diligent-Common
            volk
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libxxhashrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libglslangrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libSPIRVrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libMachineIndependentrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libGenericCodeGenrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libOGLCompilerrd.a"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libOSDependentrd.a"
        )
    endif()
    target_link_libraries(dantes_inferno PRIVATE
        rex::runtime
        rex::gpu-xenos
        android
        log
        adrenotools
        aaudio
        OpenSLES
    )
    target_include_directories(dantes_inferno PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/generated/default"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/libadrenotools/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/thirdparty/imgui"
        "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/share/rexglue"
    )
    if(TARGET main_hook)
        add_dependencies(dantes_inferno
            main_hook
            hook_impl
            file_redirect_hook
            gsl_alloc_hook
        )
    endif()

    # Optional Title Update 2 (TU2, 0xD70000) dual-engine module built alongside
    # Base 1.0 (0xBA0000) so decrypted/standalone TU2 RGH releases (e.g. PT-BR
    # translation patches) and Base+TU2 installs boot natively without modifying
    # or risking the verified Base 1.0 libdantes_inferno.so binary.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2/sources.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2/sources.cmake")
        set(TU2_GENERATED_SOURCES ${GENERATED_SOURCES})

        # Fix only affected TU2 units in the build tree. Keep SDK output and Base intact.
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(tu2_fix_script "${CMAKE_CURRENT_SOURCE_DIR}/tools/android_tu2_fixes.py")
        set(tu2_fixed "${CMAKE_CURRENT_BINARY_DIR}/tu2_fixed")
        set(tu2_source "${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${tu2_fix_script}" ${TU2_GENERATED_SOURCES})
        execute_process(COMMAND "${Python3_EXECUTABLE}" "${tu2_fix_script}"
                        "${tu2_source}" "${tu2_fixed}"
                        OUTPUT_VARIABLE fixed_units OUTPUT_STRIP_TRAILING_WHITESPACE
                        COMMAND_ERROR_IS_FATAL ANY)
        foreach(unit IN LISTS fixed_units)
            list(FIND TU2_GENERATED_SOURCES "${tu2_source}/${unit}" idx)
            if(idx LESS 0)
                message(FATAL_ERROR "Unexpected TU2 source: ${unit}")
            endif()
            list(REMOVE_AT TU2_GENERATED_SOURCES ${idx})
            list(INSERT TU2_GENERATED_SOURCES ${idx} "${tu2_fixed}/${unit}")
        endforeach()

        add_library(dantes_inferno_tu2_recomp OBJECT ${TU2_GENERATED_SOURCES})
        target_compile_definitions(dantes_inferno_tu2_recomp PRIVATE
            REXGLUE_BUILD_CONFIG="Release"
            __ANDROID__
            DANTES_TU2_BUILD
        )
        target_include_directories(dantes_inferno_tu2_recomp PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2"
        )
        target_link_libraries(dantes_inferno_tu2_recomp PRIVATE rex::runtime)
        target_precompile_headers(dantes_inferno_tu2_recomp PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2/dantes_inferno_pch.h"
        )
        set_target_properties(dantes_inferno_tu2_recomp PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN TRUE
        )

        set(DANTES_ANDROID_TU2_SOURCES
            src/dantes_driver.cpp
            src/dantes_main_android.cpp
            src/dantes_iso_installer.cpp
            src/rex_app.cpp
            src/tu2_runtime_hooks.cpp
            $<TARGET_OBJECTS:dantes_inferno_tu2_recomp>
        )
        if(DANTE_NATIVE_ENABLED)
            set(DANTE_RENDERER_TU2_SOURCES ${DANTE_RENDERER_SOURCES})
            list(REMOVE_ITEM DANTE_RENDERER_TU2_SOURCES src/renderer/d3d_hooks.cpp)
            list(APPEND DANTE_RENDERER_TU2_SOURCES src/renderer/d3d_hooks_tu2.cpp)
            list(APPEND DANTES_ANDROID_TU2_SOURCES ${DANTE_RENDERER_TU2_SOURCES})
        endif()

        add_library(dantes_inferno_tu2 SHARED ${DANTES_ANDROID_TU2_SOURCES})
        target_compile_definitions(dantes_inferno_tu2 PRIVATE
            REXGLUE_BUILD_CONFIG="Release"
            __ANDROID__
            DANTES_TU2_BUILD
        )
        if(DANTE_NATIVE_ENABLED)
            target_compile_definitions(dantes_inferno_tu2 PRIVATE
                DANTESINFERNO_NATIVE_RENDERER
                PLATFORM_ANDROID=1
            )
            target_include_directories(dantes_inferno_tu2 BEFORE PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/glslang"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/glslang/StandAlone"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src/thirdparty/spirv-headers/include"
            )
            target_include_directories(dantes_inferno_tu2 PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/src/renderer"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics/GraphicsEngine/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Graphics/GraphicsEngineVulkan/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Platforms/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Platforms/Android/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Primitives/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/Common/interface"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/ThirdParty/Vulkan-Headers/include"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/diligent-core/ThirdParty/xxHash"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk-src"
            )
            target_link_libraries(dantes_inferno_tu2 PRIVATE
                Diligent-GraphicsEngineVk-static
                Diligent-GraphicsTools
                Diligent-Common
                volk
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libxxhashrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libglslangrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libSPIRVrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libMachineIndependentrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libGenericCodeGenrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libOGLCompilerrd.a"
                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/lib/libOSDependentrd.a"
            )
        endif()
        target_link_libraries(dantes_inferno_tu2 PRIVATE
            rex::runtime
            rex::gpu-xenos
            android
            log
            adrenotools
            aaudio
            OpenSLES
        )
        target_include_directories(dantes_inferno_tu2 PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/generated/tu2"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/libadrenotools/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/thirdparty/imgui"
            "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/share/rexglue"
        )
        set_target_properties(dantes_inferno_tu2 PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN TRUE
        )
        target_link_options(dantes_inferno_tu2 PRIVATE
            "-Wl,-Bsymbolic-functions"
            "-Wl,-z,max-page-size=16384"
        )
        if(TARGET main_hook)
            add_dependencies(dantes_inferno_tu2
                main_hook
                hook_impl
                file_redirect_hook
                gsl_alloc_hook
            )
        endif()
    endif()
elseif(WIN32)
    list(APPEND DANTESINFERNO_SOURCES src/dantes_inferno.rc)
    add_executable(dantes_inferno WIN32 ${DANTESINFERNO_SOURCES})
    rexglue_setup_target(dantes_inferno GPU_PLUGINS xenos)
else()
    add_executable(dantes_inferno ${DANTESINFERNO_SOURCES})
    rexglue_setup_target(dantes_inferno GPU_PLUGINS xenos)
endif()

if(NOT MSVC AND (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64" OR ANDROID_ABI MATCHES "arm64-v8a"))
    # Base ARMv8-A architecture supported across ARM64 devices
    # Optimization flags for ARM64 recompilation:
    # -O3: Maximum optimization level for speed
    # -mtune=cortex-a78: Modern big-core scheduling tuning (100% ARMv8-A compatible)
    # -fno-semantic-interposition: Allow interprocedural inlining and direct calls across TUs
    # -fomit-frame-pointer: Free up x29 frame pointer register for codegen register allocation
    # -fno-stack-protector: Eliminate 20,000+ stack canary checks inserted across recompiled guest functions
    # -ffp-contract=fast: Allow ARM64 fused multiply-add (fmla/fmls) instructions for vector math
    # -fvectorize: Enable aggressive LLVM loop and SLP vectorization
    target_compile_options(dantes_inferno PRIVATE
        -march=armv8-a
        -mtune=cortex-a78
        -moutline-atomics
        -O3
        -fno-semantic-interposition
        -fomit-frame-pointer
        -fno-stack-protector
        -ffp-contract=fast
        -fno-math-errno
        -fno-trapping-math
        -fvectorize
    )
    if(TARGET dantes_inferno_recomp)
        target_compile_options(dantes_inferno_recomp PRIVATE
            -march=armv8-a
            -mtune=cortex-a78
            -moutline-atomics
            -O3
            -fno-semantic-interposition
            -fomit-frame-pointer
            -fno-stack-protector
            -ffp-contract=fast
            -fno-math-errno
            -fno-trapping-math
            -fvectorize
        )
    endif()

    if(TARGET dantes_inferno_tu2)
        target_compile_options(dantes_inferno_tu2 PRIVATE
            -march=armv8-a
            -mtune=cortex-a78
            -moutline-atomics
            -O3
            -fno-semantic-interposition
            -fomit-frame-pointer
            -fno-stack-protector
            -ffp-contract=fast
            -fno-math-errno
            -fno-trapping-math
            -fvectorize
        )
    endif()
    if(TARGET dantes_inferno_tu2_recomp)
        target_compile_options(dantes_inferno_tu2_recomp PRIVATE
            -march=armv8-a
            -mtune=cortex-a78
            -moutline-atomics
            -O3
            -fno-semantic-interposition
            -fomit-frame-pointer
            -fno-stack-protector
            -ffp-contract=fast
            -fno-math-errno
            -fno-trapping-math
            -fvectorize
        )
    endif()

    # Optimize across the many generated recompilation translation units.
    if(ANDROID AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(dantes_inferno PRIVATE -flto=thin)
        target_link_options(dantes_inferno PRIVATE -flto=thin -fuse-ld=lld -Wl,--thinlto-jobs=4)
        if(TARGET dantes_inferno_tu2)
            target_compile_options(dantes_inferno_tu2 PRIVATE -flto=thin)
            target_compile_options(dantes_inferno_tu2_recomp PRIVATE -flto=thin)
            target_link_options(dantes_inferno_tu2 PRIVATE -flto=thin -fuse-ld=lld -Wl,--thinlto-jobs=4)
        endif()
    else()
        include(CheckIPOSupported)
        check_ipo_supported(RESULT DANTESINFERNO_IPO_SUPPORTED OUTPUT DANTESINFERNO_IPO_ERROR)
        if(DANTESINFERNO_IPO_SUPPORTED)
            set_property(TARGET dantes_inferno PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
            if(TARGET dantes_inferno_recomp)
                set_property(TARGET dantes_inferno_recomp
                    PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
            endif()
        else()
            message(WARNING "LTO unavailable for dantes_inferno: ${DANTESINFERNO_IPO_ERROR}")
        endif()
    endif()
endif()

if(ANDROID)
    # Hide internal/recompiled symbols so ThinLTO can inline across TUs and kill internal PLT stubs.
    # JNI entrypoints (JNIEXPORT) and SDL_main remain explicitly exported with visibility("default").
    set_target_properties(dantes_inferno PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN TRUE
    )
    # Direct intra-library calls + Android 15+ 16 KB page size alignment:
    target_link_options(dantes_inferno PRIVATE
        "-Wl,-Bsymbolic-functions"
        "-Wl,-z,max-page-size=16384"
    )
    if(TARGET main_hook)
        target_link_options(main_hook PRIVATE "-Wl,-z,max-page-size=16384")
        target_link_options(hook_impl PRIVATE "-Wl,-z,max-page-size=16384")
        target_link_options(file_redirect_hook PRIVATE "-Wl,-z,max-page-size=16384")
        target_link_options(gsl_alloc_hook PRIVATE "-Wl,-z,max-page-size=16384")
    endif()
endif()

target_include_directories(dantes_inferno PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/rexglue-sdk/thirdparty/imgui"
)

option(DANTESINFERNO_BUILD_LAUNCHER "Build the native Qt launcher" ON)
option(DANTESINFERNO_LAUNCHER_BUILD_TESTS "Build Qt launcher tests" ON)
if(DANTESINFERNO_BUILD_LAUNCHER AND UNIX AND NOT APPLE)
    find_package(Qt6 6.4 COMPONENTS Core Gui Widgets QUIET)
    if(Qt6_FOUND)
        if(DANTESINFERNO_LAUNCHER_BUILD_TESTS)
            enable_testing()
        endif()
        add_subdirectory(launcher-linux)
    else()
        message(WARNING
            "Qt 6.4+ was not found; dantes_inferno_launcher will not be built")
    endif()
endif()
