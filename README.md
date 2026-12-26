# Honeyed Skin - Clinging Fluid Physics

Thick liquid for Skyrim SE that clings to skin, creeps, strings, drips and pools.
MIT licence. Stage 3: liquid lands on, clings to and slides over the player, running drops leave streaks, and more of it
lies in puddles that creep, join and run off as drops. A test bench
runs drops, rain, shots and a stress test; every run is measured and logged.

The body it touches is made at run time from whatever body is loaded, so it follows
BodySlide shapes, other heads and other races. Only the player for now.

**Making a mod of your own?** See `docs/FOR_MODDERS.md`: what you can take, how it fits together and what
Skyrim does that you may not expect. `examples/one_drop.cpp` is the smallest program that uses it.

Settings: SKSE Menu Framework (optional), pages under "Honeyed Skin", or `SKSE/Plugins/HoneyedSkin.ini`.
Each liquid is a file in `SKSE/Plugins/HoneyedSkin/Liquids`: copy one and change it to make your own.

Offline tests:
`c++ -std=c++20 -O2 -Isrc tests/strand_test.cpp src/core/Strand.cpp && ./a.out`
`c++ -std=c++20 -O2 -pthread -Isrc tests/tube_test.cpp src/core/*.cpp && ./a.out data/meshes/HoneyedSkin/TestTube.nif`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/body_test.cpp src/core/*.cpp && ./a.out`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/trail_test.cpp src/core/*.cpp && ./a.out data/meshes/HoneyedSkin/TestTube.nif`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/beside_test.cpp src/core/*.cpp && ./a.out`
`c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/film_test.cpp src/core/*.cpp && ./a.out`

`tools/make_test_mesh.py data` rebuilds the test mesh and textures.

Log: `Documents\My Games\Skyrim Special Edition\SKSE\HoneyedSkin.log`
Design: `docs/DESIGN.md`
