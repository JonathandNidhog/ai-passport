file(TO_CMAKE_PATH "$ENV{IDF_PATH}/components/bootloader_support/private_include"
     BOOTLOADER_SUPPORT_PRIVATE_INCLUDE)

idf_component_register(
    SRCS "recovery_boot_hook.c"
    PRIV_REQUIRES bootloader_support
    PRIV_INCLUDE_DIRS "${BOOTLOADER_SUPPORT_PRIVATE_INCLUDE}"
)
