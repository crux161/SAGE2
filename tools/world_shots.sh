#!/bin/zsh
# SPDX-License-Identifier: Apache-2.0
# Render still views of the streamed world (macOS).
# usage: tools/world_shots.sh OUTDIR [VIEWS] [extra player arguments, e.g. --fx SAGE_Bloom]
# Environment: BUILD (build tree, default build/m03). Stops the player after 170 s.
set -e
[[ -n $1 ]] || { sed -n 4,5p $0; exit 2; }
root=${0:A:h:h}; out=${1:A}; views=${2:-$root/docs/evidence/open-world-look/views.txt}; views=${views:A}
build=${BUILD:-$root/build/m03}; build=${build:A}
export MVK_CONFIG_LOG_LEVEL=1 SAGE2_PRESENT_IMMEDIATE=1
export VK_DRIVER_FILES=$root/.cache/vulkan/MoltenVK/MoltenVK/dynamic/dylib/macOS/MoltenVK_icd.json
export VK_ICD_FILENAMES=$VK_DRIVER_FILES
mkdir -p $out; cd $root
exec perl -e 'alarm 170; exec @ARGV or die' $build/runtime/player/sage2_player.app/Contents/MacOS/sage2_player \
  --world-shots $views --capture-dir $out --world-file $build/shots.sage2world ${@:3}
