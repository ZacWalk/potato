# Generates a translation unit exposing res/master.css as
# wv_master_stylesheet(). The user-agent stylesheet is part of the
# library's rendering semantics, so it is compiled in rather than left for the
# host to supply.
#
# Invoked at build time: cmake -DINPUT=<css> -DOUTPUT=<c> -P embed_master_css.cmake

file(READ "${INPUT}" css_hex HEX)

string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " css_bytes "${css_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f], ){16})" "\\1\n\t" css_wrapped "${css_bytes}")

file(WRITE "${OUTPUT}"
"// Generated from ${INPUT} by embed_master_css.cmake - do not edit.

#include \"wv.h\"

static const uint8_t g_master_css[] = {
\t${css_wrapped}0x00
};

dd_string wv_master_stylesheet(void)
{
\treturn dd_string_make(g_master_css, sizeof g_master_css - 1);
}
")

