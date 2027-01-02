#!/usr/bin/env bash
set -euo pipefail
if (( $# < 2 )); then
    printf '%s\n' 'Kullanım: build-document.sh UYGULAMA.ns ÇIKTI.app [EKRAN.ns...]' >&2
    exit 2
fi
engine=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build=${NOPEN_UI_BUILD:-"$engine/build"}
compiler="$build/compiler/Nopen.Compiler.dll"
ui="$build/document-compiler/NopenUI.Document.dll"
case "${NOPEN_UI_PROFILE:-mobile}" in
    mobile) prototype="$engine/ui/script/arayuz-mobil.ns"; library="$build/mobile/arayüz.nbl" ;;
    full) prototype="$engine/ui/script/arayuz.ns"; library="$build/arayüz.nbl" ;;
    *) printf '%s\n' 'Geçersiz NopenUI profili' >&2; exit 2 ;;
esac
input=$1
output=$2
shift 2
mkdir -p "$(dirname "$output")"
generated="${output%.app}.generated.ns"
dotnet "$ui" "$prototype" "$input" "$generated" "$@"
imports=()
for verb in düğüm olay girdi ekle temizle yenile 'adlı girdi' 'adlı ekle' 'adlı temizle'; do
    imports+=(--native-import "Köprü.$verb" nopen.ui.tree "$verb")
done
dotnet "$compiler" compile "$generated" --katı -o "$output" \
    --reference "$library" --native-manifest "$build/nopen.ui.tree.npm2" "${imports[@]}"
