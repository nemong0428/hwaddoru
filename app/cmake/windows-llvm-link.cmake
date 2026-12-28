# LLD embeds the standard application manifest itself. CMake's MSVC wrapper
# otherwise attempts to run Microsoft's Windows-only mt.exe on the macOS host.
if(CMAKE_CROSSCOMPILING AND WIN32)
    foreach(lang C CXX)
        set(CMAKE_${lang}_LINK_EXECUTABLE
            "<CMAKE_LINKER> /nologo <OBJECTS> /out:<TARGET> /implib:<TARGET_IMPLIB> /pdb:<TARGET_PDB> /version:<TARGET_VERSION_MAJOR>.<TARGET_VERSION_MINOR> <LINK_FLAGS> /MANIFEST:EMBED <LINK_LIBRARIES>")
        set(CMAKE_${lang}_CREATE_SHARED_LIBRARY
            "<CMAKE_LINKER> /nologo <OBJECTS> /out:<TARGET> /implib:<TARGET_IMPLIB> /pdb:<TARGET_PDB> /dll /version:<TARGET_VERSION_MAJOR>.<TARGET_VERSION_MINOR> <LINK_FLAGS> /MANIFEST:EMBED <LINK_LIBRARIES>")
        set(CMAKE_${lang}_CREATE_SHARED_MODULE "${CMAKE_${lang}_CREATE_SHARED_LIBRARY}")
    endforeach()
endif()
