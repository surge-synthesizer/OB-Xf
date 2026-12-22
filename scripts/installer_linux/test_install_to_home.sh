#!/usr/bin/env bash

# usage: test_install_to_home.sh path/to/ob-xf-Linux.zip

set -euo pipefail

ZIP="$1"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

unzip -q "${ZIP}" -d "${WORK}/un zipped"
SCRIPT="$(find "${WORK}/un zipped" -name install-to-home.sh)"
[[ -x ${SCRIPT} ]] || fail "no executable install-to-home.sh in the zip"
PRODUCTS="$(dirname "${SCRIPT}")"

same() {
    diff -r "$1" "$2" || fail "$2 does not match the zip"
}

check_installed() {
    local factory="$1/Surge Synth Team/OB-Xf"
    same "${PRODUCTS}/OB-Xf.vst3" "${HOME}/.vst3/OB-Xf.vst3"
    same "${PRODUCTS}/OB-Xf.clap" "${HOME}/.clap/OB-Xf.clap"
    same "${PRODUCTS}/OB-Xf.lv2" "${HOME}/.lv2/OB-Xf.lv2"
    same "${PRODUCTS}/OB-Xf" "${HOME}/.local/bin/OB-Xf"
    same "${PRODUCTS}/Surge Synth Team/OB-Xf" "${factory}"
    [[ -x "${HOME}/.local/bin/OB-Xf" ]] || fail "standalone is not executable"
    [[ -d "${factory}/Themes/Default" ]] || fail "no Default theme"
    [[ -n "$(find "${factory}/Patches" -name '*.fxp' -print -quit)" ]] || fail "no patches"
    check_no_temps
}

check_no_temps() {
    [[ -z "$(find "${WORK}" -name '.obxf-install-*')" ]] || fail "temporary files left behind"
}

check_uninstalled() {
    local left
    left="$(find "${WORK}/homes" ! -type d ! -name mine.fxp)"
    [[ -z ${left} ]] || fail "uninstall left ${left}"
    [[ ! -e "$1/Surge Synth Team" ]] || fail "uninstall left the factory folder"
}

new_home() {
    export HOME="${WORK}/homes/$1"
    mkdir -p "${HOME}/Documents/Surge Synth Team/OB-Xf/Patches"
    touch "${HOME}/Documents/Surge Synth Team/OB-Xf/Patches/mine.fxp"
}

unset XDG_DATA_HOME

echo "== default location, install, upgrade, uninstall"
new_home "a user"
"${SCRIPT}"
check_installed "${HOME}/.local/share"
touch "${HOME}/.local/share/Surge Synth Team/OB-Xf/Patches/stale.fxp"
touch "${HOME}/.vst3/OB-Xf.vst3/stale"
before="$(find "${HOME}" | sort)"
for answer in "n" ""; do
    for mode in "" "--uninstall"; do
        if OUT="$("${SCRIPT}" ${mode:+"${mode}"} <<<"${answer}")"; then
            fail "'${answer}' did not stop ${mode:-the upgrade}"
        fi
        grep -q "Patches/stale.fxp" <<<"${OUT}" || fail "extra patch was not listed"
    done
done
if "${SCRIPT}" </dev/null; then
    fail "upgraded without an answer"
fi
[[ "$(find "${HOME}" | sort)" == "${before}" ]] || fail "a declined prompt changed files"
"${SCRIPT}" <<<"y"
check_installed "${HOME}/.local/share"
"${SCRIPT}" --yes </dev/null >/dev/null
check_installed "${HOME}/.local/share"
"${SCRIPT}" --uninstall --yes
check_uninstalled "${HOME}/.local/share"
[[ -e "${HOME}/Documents/Surge Synth Team/OB-Xf/Patches/mine.fxp" ]] || fail "user patch was removed"

echo "== XDG_DATA_HOME"
new_home xdg
export XDG_DATA_HOME="${HOME}/my data"
"${SCRIPT}" >/dev/null
check_installed "${XDG_DATA_HOME}"
[[ ! -e "${HOME}/.local/share" ]] || fail "XDG_DATA_HOME was ignored"
"${SCRIPT}" --uninstall --yes >/dev/null
check_uninstalled "${XDG_DATA_HOME}"

echo "== relative XDG_DATA_HOME is ignored"
new_home relative
export XDG_DATA_HOME="relative"
"${SCRIPT}" >/dev/null
check_installed "${HOME}/.local/share"
"${SCRIPT}" --uninstall --yes >/dev/null
unset XDG_DATA_HOME

echo "== an incomplete zip changes nothing"
new_home incomplete
mv "${PRODUCTS}/Surge Synth Team" "${WORK}/aside"
if "${SCRIPT}"; then
    fail "installed without factory content"
fi
[[ ! -e "${HOME}/.vst3" ]] || fail "a failed install changed the home directory"

echo "PASS"
