# Honeyed Skin - Clinging Fluid Physics

Thick liquid for Skyrim SE that clings to skin, creeps, strings, drips and pools.
MIT licence. Stage 2: liquid lands on, clings to and slides over the player, and running drops leave streaks. A test bench
runs drops, rain, shots and a stress test; every run is measured and logged.

The body it touches is made at run time from whatever body is loaded, so it follows
BodySlide shapes, other heads and other races. Only the player for now.

Settings: SKSE Menu Framework (optional), page "Honeyed Skin", or `SKSE/Plugins/HoneyedSkin.ini`.

Offline tests:
`c++ -std=c++20 -O2 -Isrc tests/strand_test.cpp src/core/Strand.cpp && ./a.out`
`c++ -std=c++20 -O2 -pthread -Isrc tests/tube_test.cpp src/core/*.cpp && ./a.out data/meshes/HoneyedSkin/TestTube.nif`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/body_test.cpp src/core/*.cpp && ./a.out`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/trail_test.cpp src/core/*.cpp && ./a.out data/meshes/HoneyedSkin/TestTube.nif`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/beside_test.cpp src/core/*.cpp && ./a.out`

`tools/make_test_mesh.py data` rebuilds the test mesh and textures.

Log: `Documents\My Games\Skyrim Special Edition\SKSE\HoneyedSkin.log`
Design: `docs/DESIGN.md`
