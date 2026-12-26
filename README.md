# Honeyed Skin - Clinging Fluid Physics

Thick liquid for Skyrim SE that clings to skin, creeps, strings, drips and pools.
MIT licence. Stage 1: one strand on the player, pulled from the right hand to the left.
It stretches, thins, necks and snaps. No contact with the body yet.

Settings: SKSE Menu Framework (optional), page "Honeyed Skin", or `SKSE/Plugins/HoneyedSkin.ini`.

Offline tests:
`c++ -std=c++20 -O2 -Isrc tests/strand_test.cpp src/core/Strand.cpp && ./a.out`
`c++ -std=c++20 -O2 -Isrc tests/tube_test.cpp src/core/*.cpp && ./a.out data/meshes/HoneyedSkin/TestTube.nif`

`tools/make_test_mesh.py data` rebuilds the test mesh and textures.

Log: `Documents\My Games\Skyrim Special Edition\SKSE\HoneyedSkin.log`
Design: `docs/DESIGN.md`
