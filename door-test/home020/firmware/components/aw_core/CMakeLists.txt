idf_component_register(
    SRCS "aw_crc8.c" "aw_link.c" "aw_sha256.c" "aw_update.c" "aw_pieces.c" "aw_portal.c"
    INCLUDE_DIRS "include"
    LDFRAGMENTS "linker.lf")
