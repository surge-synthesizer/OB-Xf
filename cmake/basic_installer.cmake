# A basic installer setup.
#
# This cmake file introduces these targets
#  obxf-staged:      moves all the built assets to a well named directory
#  obxf-installer:   depends on obxf-staged, builds an installer
#  obxf-installer-package:   windows only, packages what is already staged
#
# Right now obxf-installer builds just the crudest zip file but this is the target
# on which we will hang the proper installers later

set(OBXF_PRODUCT_DIR ${CMAKE_BINARY_DIR}/obxf_products)
file(MAKE_DIRECTORY ${OBXF_PRODUCT_DIR})

add_custom_target(obxf-staged)
add_custom_target(obxf-installer)

set(TARGET_BASE OB-Xf)

function(obxf_package format)
    get_target_property(output_dir ${TARGET_BASE} RUNTIME_OUTPUT_DIRECTORY)

    if(TARGET ${TARGET_BASE}_${format})
        add_dependencies(obxf-staged ${TARGET_BASE}_${format})
        add_custom_command(
                TARGET obxf-staged
                POST_BUILD
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                COMMAND echo "Installing ${output_dir}/${format} to ${OBXF_PRODUCT_DIR}"
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${output_dir}/${format}/ ${OBXF_PRODUCT_DIR}/
        )
    endif()
endfunction()

obxf_package(VST3)
obxf_package(AU)
obxf_package(CLAP)
obxf_package(LV2)
obxf_package(Standalone)

if (WIN32)
    message(STATUS "Including special windows cleanup installer stage")
    add_custom_command(TARGET obxf-staged
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMAND ${CMAKE_COMMAND} -E echo "Cleaning up windows goobits"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${OBXF_PRODUCT_DIR}/${TARGET_BASE}.exp"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${OBXF_PRODUCT_DIR}/${TARGET_BASE}.a64n.exp"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${OBXF_PRODUCT_DIR}/${TARGET_BASE}.ilk"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${OBXF_PRODUCT_DIR}/${TARGET_BASE}.lib"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${OBXF_PRODUCT_DIR}/${TARGET_BASE}.pdb"
            )
endif ()

add_dependencies(obxf-installer obxf-staged)

set(OBXF_PACKAGE_TARGETS obxf-installer)
if (WIN32)
    # obxf-installer restages, which would overwrite the files ci has signed
    add_custom_target(obxf-installer-package)
    list(APPEND OBXF_PACKAGE_TARGETS obxf-installer-package)
endif ()

foreach (PKG ${OBXF_PACKAGE_TARGETS})
    add_custom_command(
            TARGET ${PKG}
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMAND echo "Installing ${output_dir}/${format} to ${OBXF_PRODUCT_DIR}"
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/LICENSE ${OBXF_PRODUCT_DIR}/
    )
endforeach ()


find_package(Git)

if (NOT DEFINED OBXF_BUILD_VERSION)
    string(TIMESTAMP OBXF_DATE "%Y-%m-%d")
    set(OBXF_BUILD_VERSION "${OBXF_DATE}-${GIT_COMMIT_HASH}")
endif()

message(STATUS "OBXF_BUILD_VERSION = ${OBXF_BUILD_VERSION}")

set(OBXF_BASE ob-xf-${CMAKE_SYSTEM_NAME}${OBXF_EXTRA_ZIP_NAME}-${OBXF_BUILD_VERSION})
set(OBXF_ZIP ${OBXF_BASE}.zip)
set(OBXF_ASSETS_ZIP ob-xf-assets-${OBXF_BUILD_VERSION}.zip)
message(STATUS "Zip File Name is ${OBXF_ZIP}")

if (APPLE)
    message(STATUS "Configuring for mac installer")
    add_custom_command(
            TARGET obxf-installer
            POST_BUILD
            USES_TERMINAL
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
            COMMAND ${CMAKE_COMMAND} -E make_directory installer
            COMMAND ${CMAKE_SOURCE_DIR}/libs/sst/sst-plugininfra/scripts/installer_mac/make_installer.sh "OB-Xf" ${OBXF_PRODUCT_DIR} ${CMAKE_SOURCE_DIR}/resources/installer_mac ${CMAKE_BINARY_DIR}/installer "${OBXF_BUILD_VERSION}" "${CMAKE_SOURCE_DIR}/assets/installer"
    )
elseif (WIN32)
    message(STATUS "Configuring for win installer")
    foreach (PKG ${OBXF_PACKAGE_TARGETS})
        add_custom_command(
            TARGET ${PKG}
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
            COMMAND ${CMAKE_COMMAND} -E make_directory installer
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/resources/installer/ZipReadmeWindows.txt ${OBXF_PRODUCT_DIR}/Readme.txt
            COMMAND 7z a -r installer/${OBXF_ZIP} ${OBXF_PRODUCT_DIR}/
            COMMAND ${CMAKE_COMMAND} -E echo "ZIP Installer in: installer/${OBXF_ZIP}"
        )
        if (TARGET innosetup::compiler)
            add_dependencies(${PKG} innosetup::compiler)
            add_custom_command(
                    TARGET ${PKG}
                    POST_BUILD
                    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
                    COMMAND ${CMAKE_COMMAND} -E make_directory installer
                    COMMAND innosetup::compiler
                    /O"${CMAKE_BINARY_DIR}/installer" /F"${OBXF_BASE}" /DName="${TARGET_BASE}"
                    /DNameCondensed="${TARGET_BASE}" /DVersion="${GIT_COMMIT_HASH}"
                    /DID="BBE27B03-BDB9-400E-8AC1-F197B964651A"
                    /DCLAP /DVST3 /DSA
                    /DIcon="${CMAKE_SOURCE_DIR}/resources/installer/logo.ico"
                    /DBanner="${CMAKE_SOURCE_DIR}/resources/installer/banner.png"
                    /DArch=$<TARGET_PROPERTY:innosetup::compiler,ARCH_ID>
                    /DLicense="${CMAKE_SOURCE_DIR}/LICENSE"
                    /DStagedAssets="${OBXF_PRODUCT_DIR}"
                    /DData="${CMAKE_SOURCE_DIR}/assets/installer" "$<TARGET_PROPERTY:innosetup::compiler,INSTALL_SCRIPT>"
            )
        endif()
    endforeach ()
else ()
    message(STATUS "Basic Installer: Target is installer/${OBXF_ZIP}")
    add_custom_command(
            TARGET obxf-installer
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
            COMMAND ${CMAKE_COMMAND} -E make_directory installer
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${OBXF_PRODUCT_DIR}/Surge Synth Team"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/installer/Surge Synth Team" "${OBXF_PRODUCT_DIR}/Surge Synth Team"
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/resources/installer_linux/install-to-home.sh ${OBXF_PRODUCT_DIR}/
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/resources/installer/ZipReadmeLinux.txt ${OBXF_PRODUCT_DIR}/Readme.txt
            COMMAND ${CMAKE_COMMAND} -E tar cvf installer/${OBXF_ZIP} --format=zip ${OBXF_PRODUCT_DIR}/
            COMMAND ${CMAKE_COMMAND} -E echo "Installer in: installer/${OBXF_ZIP}")

    add_custom_command(
            TARGET obxf-installer
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            USES_TERMINAL
            COMMAND ${CMAKE_COMMAND} -E env DEB_BASE_VERSION=${CMAKE_PROJECT_VERSION_MAJOR}.${CMAKE_PROJECT_VERSION_MINOR}.${CMAKE_PROJECT_VERSION_PATCH}
                scripts/installer_linux/make_deb.sh ${OBXF_PRODUCT_DIR} ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR}/installer "${OBXF_BUILD_VERSION}" "${OBXF_EXTRA_ZIP_NAME}"
    )
    # Only build the assets zip on linux, to be CI friendly
    add_custom_command(
            TARGET obxf-installer
            POST_BUILD
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/assets/installer
            COMMAND ${CMAKE_COMMAND} -E tar cvf ${CMAKE_BINARY_DIR}/installer/${OBXF_ASSETS_ZIP} --format=zip .
            COMMAND ${CMAKE_COMMAND} -E echo "Installer assets: installer/${OBXF_ASSETS_ZIP}")

endif ()
