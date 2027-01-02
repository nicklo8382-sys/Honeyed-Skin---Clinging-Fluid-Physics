set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("HoneyedSkin")
set_version("0.9.49")
set_license("MIT")
set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")

add_rules("mode.debug", "mode.releasedbg")

target("HoneyedSkin", function()
    set_kind("shared")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "HoneyedSkin",
        author = "Riotguards",
        description = "Thick liquid that clings, creeps, strings and pools"
    })
    add_files("src/**.cpp")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
end)
