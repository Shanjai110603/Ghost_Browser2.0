# Compiles the toolbar files into the executable, so nothing on disk can
# replace them. Usage: cmake -DOUT=... -DDIR=... -DFILES=a,b -P EmbedUi.cmake
string(REPLACE "," ";" files "${FILES}")
set(body "")
set(table "")
set(i 0)
foreach(name IN LISTS files)
    file(READ "${DIR}/${name}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(APPEND body "const unsigned char kFile${i}[] = {${bytes}0};\n")
    string(APPEND table "    {\"${name}\", kFile${i}, sizeof(kFile${i}) - 1},\n")
    math(EXPR i "${i} + 1")
endforeach()
file(WRITE "${OUT}" "// Generated from ui/. Do not edit.\n#include \"app/ui_files.h\"\nnamespace ghost::app {\nnamespace {\n${body}}\nconst UiFile kUiFiles[] = {\n${table}};\nconst size_t kUiFileCount = ${i};\n}\n")
