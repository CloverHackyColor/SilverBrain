cmake_minimum_required(VERSION 3.16)
project(SilverBrain VERSION 1.0)

# ТИП СБОРКИ — КРИТИЧНО ДЛЯ ПРОИЗВОДИТЕЛЬНОСТИ!
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
option(DEPLOY "Copy Qt frameworks/libs into the bundle after build" ON)

# Отключаем debug-логи GGML
add_compile_definitions(NDEBUG)
add_compile_definitions(GGML_LOG_LEVEL=0)

# Принудительные флаги оптимизации для всех целей
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG" CACHE STRING "" FORCE)

# Отключаем Metal shader debug
set(GGML_METAL_SHADER_DEBUG OFF CACHE BOOL "" FORCE)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# QT NAMES говорит: искать Qt6, если нет — Qt5. QT_VERSION_MAJOR определится
# автоматически из найденной версии
if(APPLE AND NOT DEFINED CMAKE_PREFIX_PATH)
    # На маке Qt живёт в нестандартном месте MacPorts — подсвечиваем путь
    list(PREPEND CMAKE_PREFIX_PATH "/opt/local/libexec/qt6")
endif()
# Пробуем Qt6, при отсутствии — Qt5
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Quick QuickControls2 Widgets Network Svg)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Quick QuickControls2 Widgets Network Svg)

find_package(OpenMP REQUIRED)

message(STATUS "Using Qt ${QT_VERSION_MAJOR}: ${Qt${QT_VERSION_MAJOR}_DIR}")

# llama.cpp как статическая библиотека
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(LLAMA_TESTS_INSTALL  OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_COMMON  ON  CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER   OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_APP      OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_UI       OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_MTMD     ON  CACHE BOOL "" FORCE)
set(LLAMA_BUILD_IS_DEV   OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE          ON  CACHE BOOL "" FORCE) 
set(GGML_OPENMP         ON CACHE BOOL "" FORCE)

set(BUILD_PRECOMPILE_LIB ON CACHE BOOL "" FORCE)
if(APPLE)
   # Метал-шейдер вкомпилирован в бинарник — .app самодостаточен
    set(GGML_METAL_EMBED_LIBRARY ON CACHE BOOL "" FORCE)
    

    set(MACOS_RES_DIR ${CMAKE_SOURCE_DIR}/platforms/macos)

    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-unused-const-variable -Wno-unused-function")
endif()

set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static libraries" FORCE)
add_subdirectory(third_party/llama.cpp)
# tree-sitter
add_subdirectory(third_party/tree-sitter)

# 2. Исходники парсера для C++ (добавляем их прямо в наш проект)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tree-sitter-cpp/src/scanner.cpp")
    set(TREE_SITTER_CPP_SCANNER "third_party/tree-sitter-cpp/src/scanner.cpp")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tree-sitter-cpp/src/scanner.cc")
    set(TREE_SITTER_CPP_SCANNER "third_party/tree-sitter-cpp/src/scanner.cc")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tree-sitter-cpp/src/scanner.c")
    set(TREE_SITTER_CPP_SCANNER "third_party/tree-sitter-cpp/src/scanner.c")
else()
    message(FATAL_ERROR "Cannot find scanner file in third_party/tree-sitter-cpp/src/")
endif()

set(TREE_SITTER_CPP_SOURCES
    third_party/tree-sitter-cpp/src/parser.c
    ${TREE_SITTER_CPP_SCANNER}
)
# Отключаем предупреждения для стороннего сгенерированного кода, чтобы не засорять вывод
set_source_files_properties(${TREE_SITTER_CPP_SOURCES} PROPERTIES COMPILE_FLAGS "-w")

# tree-sitter-cpp
#add_subdirectory(third_party/tree-sitter-cpp)
if(APPLE)
    get_target_property(GGML_METAL_BINARY_DIR ggml-metal BINARY_DIR)
    get_target_property(GGML_METAL_SOURCE_DIR ggml-metal SOURCE_DIR)

    set(GGML_METAL_INCLUDE_DIR
        "${GGML_METAL_SOURCE_DIR}/.."
    )
endif()
qt_add_resources(QML_RESOURCES src/ui/qml.qrc)

# ---------------------------------------------------------------- Windows ---
# Слово WIN32 ставит подсистему GUI: без него рядом с окном будет
# висеть чёрное окно cmd
if(WIN32)
   set(APP_WIN32 WIN32)
endif()

add_executable(SilverBrain
    ${APP_WIN32}
    src/main.cpp
    src/core/llama-engine.cpp
    src/core/llama-engine.h
    src/core/chat-model.cpp
    src/core/chat-model.h
    src/core/embedding-engine.h
    src/core/embedding-engine.cpp
    src/core/code-chunk.h
    src/core/code-indexer.h
    src/core/code-indexer.cpp
    src/core/code-index.h
    src/core/code-index.cpp
    src/core/code-retriever.h
    src/core/code-retriever.cpp
    src/core/gguf-helper.h
    src/core/silverbrain-engine.h
    src/core/silverbrain-engine.cpp
    src/core/search-settings.h   
    src/core/search-engine.h
    src/core/tools.h              
    src/core/web-search.h
    src/core/web-search.cpp 
    src/core/web-fetch.cpp
    src/core/web-fetch.h      
    src/core/ThemeProvider.h
    src/core/ThemeProvider.cpp
    ${QML_RESOURCES}
    ${TREE_SITTER_CPP_SOURCES} 
)


# Precompile individual Metal kernels for ggml-metal.

if(BUILD_PRECOMPILE_LIB AND APPLE AND GGML_METAL_EMBED_LIBRARY AND TARGET ggml-metal)

    # The generated .metal files are created by ggml-metal's ASM commands.
    get_target_property(GGML_METAL_BINARY_DIR ggml-metal BINARY_DIR)
    set(GGML_METAL_AUTOGEN_DIR
        "${GGML_METAL_BINARY_DIR}/autogenerated"
    )

    # Keep this list in exactly the same order/names as k_lib_names[].
    set(SILVERBRAIN_METAL_KERNELS
        fa_aux
        fa_f16
        fa_f32
        fa_q4_0
        fa_q4_1
        fa_q5_0
        fa_q5_1
        fa_q8_0
        fa_tensor
        fa_vec_f16
        fa_vec_f32
        fa_vec_q4_0
        fa_vec_q4_1
        fa_vec_q5_0
        fa_vec_q5_1
        fa_vec_q8_0
        mul_mv
        mul_mv_w64
        mul_mv_mma
        mul_mm
        mul_mm_w64
        mul_mm_tensor
        quantize
        softmax
        norm
        unary
        binbcast
        reduce
        tri
        ssm
        wkv
        gated_delta_net
        solve_tri
        rope
        conv
        upscale
        argsort
        pool
        misc
    )

    set(SILVERBRAIN_METAL_OUTPUT_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/silverbrain-metal-kernels"
    )

    file(MAKE_DIRECTORY "${SILVERBRAIN_METAL_OUTPUT_DIR}")

    # Match the Metal compiler flags used by ggml-metal.
    set(SILVERBRAIN_METAL_SDK "${CMAKE_OSX_SYSROOT}")
    if(NOT SILVERBRAIN_METAL_SDK)
        set(SILVERBRAIN_METAL_SDK macosx)
    endif()

    if(GGML_METAL_SHADER_DEBUG)
        set(SILVERBRAIN_METAL_XC_FLAGS
            -fno-fast-math
            -fno-inline
        )
    else()
        set(SILVERBRAIN_METAL_XC_FLAGS -O3)
    endif()

    # Подавляем шум от автосгенерированных шейдеров fa_vec_*
    list(APPEND SILVERBRAIN_METAL_XC_FLAGS
        -Wno-unused-const-variable
        -Wno-unneeded-internal-declaration
    )

    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(SILVERBRAIN_METAL_TARGET_SIM "-simulator")
    else()
        set(SILVERBRAIN_METAL_TARGET_SIM "")
    endif()

    if(GGML_METAL_MACOSX_VERSION_MIN)
        list(APPEND SILVERBRAIN_METAL_XC_FLAGS
            "-mmacosx-version-min=${GGML_METAL_MACOSX_VERSION_MIN}"
        )
    elseif(NOT GGML_METAL_TARGET_OS STREQUAL "macos"
           AND CMAKE_OSX_DEPLOYMENT_TARGET)
        list(APPEND SILVERBRAIN_METAL_XC_FLAGS
            "-mtargetos=${GGML_METAL_TARGET_OS}${CMAKE_OSX_DEPLOYMENT_TARGET}${SILVERBRAIN_METAL_TARGET_SIM}"
        )
    endif()

    if(GGML_METAL_STD)
        list(APPEND SILVERBRAIN_METAL_XC_FLAGS
            "-std=${GGML_METAL_STD}"
        )
    endif()

    set(SILVERBRAIN_METAL_LIBRARIES "")
    set(SILVERBRAIN_METAL_EMBED_ASM_FILES "")

    foreach(kind IN LISTS SILVERBRAIN_METAL_KERNELS)

        set(embed_metal
            "${GGML_METAL_AUTOGEN_DIR}/ggml-metal-embed-${kind}.metal"
        )

        set(embed_asm
            "${GGML_METAL_AUTOGEN_DIR}/ggml-metal-embed-${kind}.s"
        )

        set(air
            "${SILVERBRAIN_METAL_OUTPUT_DIR}/${kind}.air"
        )

        set(metallib
            "${SILVERBRAIN_METAL_OUTPUT_DIR}/${kind}.metallib"
        )

        list(APPEND SILVERBRAIN_METAL_LIBRARIES "${metallib}")
        list(APPEND SILVERBRAIN_METAL_EMBED_ASM_FILES "${embed_asm}")

        add_custom_command(
            OUTPUT "${metallib}"

            COMMAND xcrun -sdk "${SILVERBRAIN_METAL_SDK}"
                    metal ${SILVERBRAIN_METAL_XC_FLAGS}
                    -I "${GGML_METAL_INCLUDE_DIR}"
                    -c "${embed_metal}" -o "${air}"

            COMMAND xcrun -sdk "${SILVERBRAIN_METAL_SDK}"
                    metallib "${air}" -o "${metallib}"

            DEPENDS "${embed_asm}"

            COMMENT "Precompiling Metal kernel ${kind}"
            VERBATIM
        )

    endforeach()

    # Generate the same per-kernel SHA-256 values that the runtime loader
    # calculates from the embedded source bytes.
    set(SILVERBRAIN_METAL_FINGERPRINT
        "${SILVERBRAIN_METAL_OUTPUT_DIR}/fingerprint"
    )

    set(SILVERBRAIN_METAL_FINGERPRINT_SCRIPT
        "${CMAKE_CURRENT_BINARY_DIR}/write-silverbrain-metal-fingerprint.cmake"
    )

    file(WRITE "${SILVERBRAIN_METAL_FINGERPRINT_SCRIPT}" [=[
        if(NOT DEFINED SOURCE_DIR OR NOT DEFINED OUTPUT_FILE OR NOT DEFINED KERNEL_NAMES)
            message(FATAL_ERROR "Missing fingerprint script arguments")
        endif()

        set(content "")

        foreach(kind IN LISTS KERNEL_NAMES)
            set(source "${SOURCE_DIR}/ggml-metal-embed-${kind}.metal")

            if(NOT EXISTS "${source}")
                message(FATAL_ERROR "Missing generated Metal source: ${source}")
            endif()

            file(SHA256 "${source}" hash)
            string(APPEND content "${kind} ${hash}\n")
        endforeach()

        file(WRITE "${OUTPUT_FILE}" "${content}")
        ]=])

    add_custom_command(
        OUTPUT "${SILVERBRAIN_METAL_FINGERPRINT}"

        COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${GGML_METAL_AUTOGEN_DIR}"
                "-DOUTPUT_FILE=${SILVERBRAIN_METAL_FINGERPRINT}"
                "-DKERNEL_NAMES=${SILVERBRAIN_METAL_KERNELS}"
                -P "${SILVERBRAIN_METAL_FINGERPRINT_SCRIPT}"

        DEPENDS ${SILVERBRAIN_METAL_EMBED_ASM_FILES}

        COMMENT "Generating SilverBrain Metal kernel fingerprint"
        VERBATIM
    )

    add_custom_target(silverbrain-metal-kernels ALL
        DEPENDS
            ${SILVERBRAIN_METAL_LIBRARIES}
            "${SILVERBRAIN_METAL_FINGERPRINT}"
    )

    # The generated embedded sources must exist before precompilation.
    add_dependencies(silverbrain-metal-kernels ggml-metal)

    # Build the precompiled kernels before building the application.
    add_dependencies(SilverBrain silverbrain-metal-kernels)

endif()


# ------------------------------------------------------------------ macOS ---
if(APPLE)
    set_target_properties(SilverBrain PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.cloverhackycolor.silverbrain"
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/resources/Info.plist.in
        MACOSX_BUNDLE_ICON_FILE SilverBrain
    )

    # Иконка: кладётся внутрь .app-бандла в Contents/Resources
    set(APP_ICON_MACOS ${CMAKE_SOURCE_DIR}/platforms/macos/SilverBrain.icns)
    set_source_files_properties(${APP_ICON_MACOS} PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
    target_sources(SilverBrain PRIVATE ${APP_ICON_MACOS})
    target_sources(SilverBrain PRIVATE src/core/ThemeProvider_mac.mm)
    list(APPEND EXTRA_LIBS "-framework AppKit" "-framework Foundation")
endif()

# ------------------------------------------------------------------ Linux ---
# Специальных условий не нужно
#       OpenMP::OpenMP_CXX 
target_link_libraries(SilverBrain  
    OpenMP::OpenMP_CXX 
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Quick
    Qt${QT_VERSION_MAJOR}::QuickControls2
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Svg
    ${EXTRA_LIBS}
    llama-common
    mtmd 
    tree-sitter 
)
target_include_directories(SilverBrain PRIVATE
    third_party/llama.cpp/tools/mtmd
    third_party/tree-sitter/lib/include  # <-- Здесь лежит tree_sitter/api.h
    third_party/hnswlib                  # <-- Для hnswlib/hnswlib.h
)

if(APPLE)
    find_program(MACDEPLOYQT_EXE macdeployqt
                 HINTS /opt/local/libexec/qt6/bin
                 PATHS /opt/local/libexec/qt6/bin
                 NO_DEFAULT_PATH)
endif()

# Тяжёлое: перенос фреймворков — только при DEPLOY=ON
if(APPLE AND DEPLOY AND MACDEPLOYQT_EXE)
    add_custom_command(TARGET SilverBrain POST_BUILD
        COMMAND ${MACDEPLOYQT_EXE} $<TARGET_BUNDLE_DIR:SilverBrain>
                -qmldir=${CMAKE_SOURCE_DIR}/src/ui/qml
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_SOURCE_DIR}/platforms/macos/qt.conf
                $<TARGET_BUNDLE_DIR:SilverBrain>/Contents/Resources/qt.conf
        COMMENT "Deploying Qt frameworks into bundle")
endif()


if(BUILD_PRECOMPILE_LIB AND APPLE AND TARGET silverbrain-metal-kernels)
    add_custom_command(TARGET SilverBrain POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf
                "$<TARGET_FILE_DIR:SilverBrain>/kernels"

        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${SILVERBRAIN_METAL_OUTPUT_DIR}"
                "$<TARGET_FILE_DIR:SilverBrain>/kernels"

        COMMENT "Installing precompiled Metal kernels into application bundle"
        VERBATIM
    )
endif()

# Лёгкое: ad-hoc подпись — всегда, независимо от DEPLOY
if(APPLE)
    add_custom_command(TARGET SilverBrain POST_BUILD
        COMMAND codesign --force --deep --sign - $<TARGET_BUNDLE_DIR:SilverBrain>
        COMMENT "Ad-hoc signing bundle")
endif()

if(WIN32)
    find_program(WINDEPLOYQT_EXE windeployqt
                 HINTS "${Qt${QT_VERSION_MAJOR}_DIR}/../../../bin")

    set(SILVERBRAIN_RUNTIME_DLLS)
    foreach(runtime_target IN ITEMS llama mtmd tree-sitter ggml ggml-base ggml-cpu)
        if(TARGET ${runtime_target})
            list(APPEND SILVERBRAIN_RUNTIME_DLLS "$<TARGET_FILE:${runtime_target}>")
        endif()
    endforeach()

    add_custom_command(TARGET SilverBrain POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${SILVERBRAIN_RUNTIME_DLLS}
                $<TARGET_FILE_DIR:SilverBrain>
        COMMAND_EXPAND_LISTS
        COMMENT "Copying SilverBrain runtime DLLs")
endif()

if(WIN32 AND DEPLOY)
    if(WINDEPLOYQT_EXE)
        add_custom_command(TARGET SilverBrain POST_BUILD
            # windeployqt работает с .exe, а не с бандлом
            COMMAND ${WINDEPLOYQT_EXE}
                    --no-compiler-runtime
                    --qmldir=${CMAKE_SOURCE_DIR}/src/ui/qml
                    $<TARGET_FILE:SilverBrain>
            # qt.conf на Windows кладётся рядом с exe, в той же папке
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${CMAKE_SOURCE_DIR}/platforms/windows/qt.conf
                    $<TARGET_FILE_DIR:SilverBrain>/qt.conf
            COMMENT "Deploying Qt runtime (windeployqt)")
    endif()
endif()
