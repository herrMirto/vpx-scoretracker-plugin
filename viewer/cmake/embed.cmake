# Embeds the built single-file interface as a byte array: cmake -DINPUT=... -DOUTPUT=... -P embed.cmake
file(READ "${INPUT}" content HEX)
string(LENGTH "${content}" length)
math(EXPR size "${length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${content}")
string(REGEX REPLACE "(0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..,)" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}.tmp" "// Generated from companion/dist/index.html\n"
   "extern const unsigned char ScoreTrackerViewerHtml[] = {\n${bytes}0x00};\n"
   "extern const unsigned long ScoreTrackerViewerHtmlSize = ${size};\n")
file(COPY_FILE "${OUTPUT}.tmp" "${OUTPUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUTPUT}.tmp")
