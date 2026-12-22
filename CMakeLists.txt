cmake_minimum_required(VERSION 3.16)
project(hubbear C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(RL ${CMAKE_SOURCE_DIR}/third_party/raylib/src)
set(RAYLIB_SOURCES
    ${RL}/rcore.c ${RL}/rshapes.c ${RL}/rtextures.c ${RL}/rtext.c
    ${RL}/rmodels.c ${RL}/raudio.c ${RL}/utils.c)

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.cpp)

if(ANDROID)
    # branche Android plus bas
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(IOS_BUILD TRUE)
endif()

if(ANDROID)
    set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
    add_library(raylib STATIC ${RAYLIB_SOURCES} ${GLUE}/android_native_app_glue.c)
    target_compile_definitions(raylib PUBLIC PLATFORM_ANDROID GRAPHICS_API_OPENGL_ES2)
    target_include_directories(raylib PUBLIC ${RL} ${GLUE})
    target_compile_options(raylib PRIVATE -w -ffunction-sections -fdata-sections)

    add_library(hubbear SHARED ${GAME_SOURCES})
    target_link_libraries(hubbear PRIVATE raylib android log EGL GLESv2 OpenSLES m dl)
    target_link_options(hubbear PRIVATE -u ANativeActivity_onCreate -Wl,--gc-sections -Wl,-z,max-page-size=16384)
    target_compile_options(hubbear PRIVATE -Wall -Wno-format-security -ffunction-sections -fdata-sections)
elseif(IOS_BUILD)
    # OpenGL ES 2 + UIKit. rcore.c inclut rcore_ios.m, donc ce fichier est compilé en Objective-C.
    set_source_files_properties(${RL}/rcore.c PROPERTIES LANGUAGE OBJC COMPILE_FLAGS "-fobjc-arc")
    # miniaudio (dans raudio.c) inclut AVFoundation sur iOS : Objective-C obligatoire.
    set_source_files_properties(${RL}/raudio.c PROPERTIES LANGUAGE OBJC)
    add_library(raylib STATIC ${RAYLIB_SOURCES})
    target_compile_definitions(raylib PUBLIC PLATFORM_IOS GRAPHICS_API_OPENGL_ES2)
    target_include_directories(raylib PUBLIC ${RL})
    target_compile_options(raylib PRIVATE -w)
    # Sans ça, xcodebuild archive range libraylib.a dans l'archive -> "Generic Xcode Archive"
    # au lieu d'une archive d'app iOS, et l'export IPA échoue (method "expected one {}").
    set_target_properties(raylib PROPERTIES XCODE_ATTRIBUTE_SKIP_INSTALL "YES")
    target_link_libraries(raylib PUBLIC
        "-framework UIKit" "-framework Foundation" "-framework QuartzCore"
        "-framework OpenGLES" "-framework CoreGraphics" "-framework CoreVideo"
        "-framework AudioToolbox" "-framework AVFoundation" "-framework CoreAudio"
        "-framework Security" "-framework UserNotifications" "-framework StoreKit" m)

    # AdMob (code dans rcore_ios.m) : SDK Google téléchargé ici, à la configuration.
    # Zips des paquets Swift officiels de Google, version figée, SHA-256 vérifié.
    # Frameworks statiques : rien à embarquer dans l'app.
    function(hubbear_admob_framework name zip sha)
        set(dir ${CMAKE_BINARY_DIR}/admob)
        if(NOT EXISTS ${dir}/${name}.xcframework)
            file(DOWNLOAD https://dl.google.com/googleadmobadssdk/${zip} ${dir}/${name}.zip
                 EXPECTED_HASH SHA256=${sha} STATUS st)
            list(GET st 0 code)
            if(NOT code EQUAL 0)
                message(FATAL_ERROR "SDK AdMob : téléchargement de ${name} impossible (${st})")
            endif()
            file(ARCHIVE_EXTRACT INPUT ${dir}/${name}.zip DESTINATION ${dir})
        endif()
        # shortcut: tranche appareil (ios-arm64) seulement, donc pas de build simulateur ; passer à l'xcframework complet si besoin.
        set(slice ${dir}/${name}.xcframework/ios-arm64)
        target_compile_options(raylib PRIVATE -F${slice})
        target_link_libraries(raylib PUBLIC -F${slice} "-framework ${name}")
    endfunction()
    hubbear_admob_framework(GoogleMobileAds 9721b8258709181c/googlemobileadsios-spm-13.13.0.zip
        9721b8258709181c07ccb886f1acb60d2675e56992f70ef0780161ef2cee555b)
    hubbear_admob_framework(UserMessagingPlatform 90fe6bf3b0f4ce0d/googleusermessagingplatformios-spm-3.1.0.zip
        90fe6bf3b0f4ce0d0199628c0871de58b6f673375148b98d52348aecc86db231)
    # Les autres frameworks système viennent des liens automatiques du SDK ; JavaScriptCore n'y est pas.
    # -ObjC : demandé par Google pour charger les catégories Objective-C du SDK.
    target_link_libraries(raylib PUBLIC "-framework JavaScriptCore" "-framework WebKit" -ObjC)

    file(GLOB_RECURSE HUBBEAR_ASSETS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/assets/*)
    add_executable(hubbear MACOSX_BUNDLE ${GAME_SOURCES} ${HUBBEAR_ASSETS} ${CMAKE_SOURCE_DIR}/ios/Assets.xcassets)
    foreach(asset ${HUBBEAR_ASSETS})
        file(RELATIVE_PATH rel ${CMAKE_SOURCE_DIR}/assets ${asset})
        get_filename_component(asset_dir ${rel} DIRECTORY)
        set_source_files_properties(${asset} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${asset_dir}")
    endforeach()
    # Catalog d'icônes : doit être dans la phase Resources pour être compilé par actool.
    set_source_files_properties(${CMAKE_SOURCE_DIR}/ios/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_link_libraries(hubbear PRIVATE raylib)
    target_compile_definitions(hubbear PRIVATE PLATFORM_IOS)
    target_compile_options(hubbear PRIVATE -Wall -Wno-format-security)
    set_target_properties(hubbear PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/ios/Info.plist
        MACOSX_BUNDLE_BUNDLE_NAME "Hub Bear"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.ubear.game"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.ubear.game"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
        XCODE_ATTRIBUTE_SUPPORTED_PLATFORMS "iphoneos iphonesimulator"
        XCODE_ATTRIBUTE_SKIP_INSTALL "NO"
        XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
        # GoogleMobileAds contient du Swift, l'app non : chemins des bibliothèques Swift pour l'éditeur de liens
        # (bibliothèques de compatibilité dans la toolchain, runtime fourni par iOS dans /usr/lib/swift).
        XCODE_ATTRIBUTE_LIBRARY_SEARCH_PATHS "$(inherited) $(SDKROOT)/usr/lib/swift $(TOOLCHAIN_DIR)/usr/lib/swift/$(PLATFORM_NAME)"
        XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "/usr/lib/swift @executable_path/Frameworks")
else()
    add_library(raylib STATIC ${RAYLIB_SOURCES} ${RL}/rglfw.c)
    target_compile_definitions(raylib PUBLIC PLATFORM_DESKTOP GRAPHICS_API_OPENGL_33)
    target_include_directories(raylib PUBLIC ${RL} ${RL}/external/glfw/include)
    target_compile_options(raylib PRIVATE -w)
    if(WIN32)
        target_link_libraries(raylib PUBLIC opengl32 gdi32 winmm)
    else()
        target_link_libraries(raylib PUBLIC GL m pthread dl)
    endif()

    add_executable(hubbear ${GAME_SOURCES})
    target_link_libraries(hubbear PRIVATE raylib)
    target_compile_options(hubbear PRIVATE -Wall -Wno-format-security)
endif()
