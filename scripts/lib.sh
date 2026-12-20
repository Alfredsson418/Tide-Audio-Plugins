# Sourced by the other scripts: turns plug-in folder names (plugins/<name>) into what CMake and auval call them.
# Bash 3.2 (macOS's) has no ${x^}, hence awk.

cd "$(dirname "$0")/.."

all_plugins ()
{
    local dir
    for dir in plugins/*/CMakeLists.txt; do
        dir="${dir%/CMakeLists.txt}"
        echo "${dir#plugins/}"
    done
}

require_plugin ()
{
    [[ -n "${1:-}" && -f "plugins/$1/CMakeLists.txt" ]] && return
    echo "Unknown plug-in '${1:-}'. Choose one of: $(all_plugins | tr '\n' ' ')" >&2
    exit 1
}

# press -> Press
capitalised () { echo "$1" | awk '{ print toupper (substr ($0, 1, 1)) substr ($0, 2) }'; }

plugin_target ()  { echo "Tide$(capitalised "$1")"; }       # TidePress
plugin_product () { echo "Tide $(capitalised "$1")"; }      # Tide Press
plugin_code ()    { awk '$1 == "PLUGIN_CODE" { print $2 }' "plugins/$1/CMakeLists.txt"; }   # TdPr
# The AU type auval asks for: aumf for an effect that takes MIDI (kAudioUnitType_MusicEffect), else aufx.
plugin_type ()
{
    awk '$1 == "AU_MAIN_TYPE" { print ($2 == "kAudioUnitType_MusicEffect" ? "aumf" : "aufx"); found = 1 }
         END { if (! found) print "aufx" }' "plugins/$1/CMakeLists.txt"
}

# TIDE_LITE=ON (or 1) selects the lite build, which lives in its own build folder: "-lite" is appended to the default.
lite_on ()       { [[ "${TIDE_LITE:-}" =~ ^(1|ON|On|on|YES|yes|TRUE|true)$ ]]; }
lite_cmake ()    { if lite_on; then echo "-DTIDE_LITE=ON"; else echo "-DTIDE_LITE=OFF"; fi; }
default_build () { if lite_on; then echo "$1-lite"; else echo "$1"; fi; }   # build -> build-lite
