# Copies TEMPLATE to VARS unless VARS exists: the qemu target keeps its UEFI variable store (PRAM lives there) across runs.
if(NOT EXISTS "${VARS}")
    file(COPY_FILE "${TEMPLATE}" "${VARS}")
endif()
