#!/bin/bash
SP="$(cd "$(dirname "$0")" && pwd)"; B="/Users/laptop/Documents/Coding projects/Materialzr/materializr"
cd "$B/build_new/tests" || exit 1
/usr/bin/c++ -O1 -std=gnu++17 -arch arm64 -DHAVE_FREETYPE -DHAVE_OPENGL_EXT -DHAVE_RAPIDJSON -DHAVE_TBB -DHAVE_TK -DOCC_CONVERT_SIGNALS -I"$B/src" -I"$B/src/modeling" -I"$B/build_new/_deps/imgui-src" -I"$B/build_new/_deps/imgui-src/backends" -I"$B/build_new/_deps/glm-src" -I"$B/build_new/_deps/nlohmann_json-src/include" -isystem /opt/homebrew/include/opencascade -isystem /opt/homebrew/Cellar/sdl2/2.32.10/include/SDL2 -c "$SP/mz_spike2.cpp" -o "$SP/mz_spike2.o" 2>&1 | grep -E "error" 
LINK=$(sed -E 's#^.*-o probe_rebuild##' CMakeFiles/probe_rebuild.dir/link.txt)
eval "/usr/bin/c++ -O1 -arch arm64 -Wl,-search_paths_first -Wl,-headerpad_max_install_names -u _mzrInstallOcctSignalHandler '$SP/mz_spike2.o' '$SP/ExtrudeOp_hook.o' -o '$SP/mz_spike2' $LINK"
