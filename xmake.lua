set_xmakever("3.0.0")
add_rules("mode.release", "mode.debug")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")

option("with_mod")
    set_default(true)
    set_showmenu(true)
    set_description("Build the LeviLamina client mod DLL")
option_end()

option("shape_fit")
    set_default(true)
    set_showmenu(true)
    set_description("Compile in the partial-block hit-face shape query (enabled by default; pass --shape_fit=n to use full-cell faces)")
option_end()

if has_config("with_mod") then
    add_requires("rapidjson 2025.02.05")
    add_requires("levilamina 26.60.14", {configs = {target_type = "client"}})
    add_requires("levibuildscript 0.6.2")
end

-- Core: NO LeviLamina dependency (unit-testable standalone).
target("pearl_core")
    set_kind("static")
    set_languages("c++20")
    add_files("src/core/*.cpp")
    add_includedirs("src", {public = true})
    if is_plat("windows") then
        set_runtimes("MD")
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        add_cxflags("/utf-8")
    end
target_end()

-- Standalone unit tests (no LeviLamina, no game).
target("pearl_tests")
    set_kind("binary")
    set_languages("c++20")
    set_default(true)
    add_files("tests/test_pearl.cpp")
    add_deps("pearl_core")
    if is_plat("windows") then
        set_runtimes("MD")
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        add_cxflags("/utf-8")
    end
target_end()

target("overlay_budget_tests")
    set_kind("binary")
    set_languages("c++20")
    set_default(true)
    add_files("tests/test_overlay_budget.cpp")
    add_includedirs("src")
    if is_plat("windows") then
        set_runtimes("MD")
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        add_cxflags("/utf-8")
    end
target_end()

if has_config("with_mod") then
    target("settings_tests")
        set_kind("binary")
        set_languages("c++20")
        set_default(true)
        add_includedirs("src")
        add_packages("rapidjson")
        add_files("tests/test_settings.cpp")
        if is_plat("windows") then
            set_runtimes("MD")
            add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
            add_cxflags("/utf-8")
        end
    target_end()

    -- Client mod DLL.
    target("ProjectileTrajectory")
        set_kind("shared")
        set_languages("c++20")
        add_rules("@levibuildscript/linkrule")
        add_rules("@levibuildscript/modpacker", {
            modName = "ProjectileTrajectory",
            modFile = "ProjectileTrajectory.dll",
            modVersion = "1.0.0",
            modPlatform = "client"
        })
        add_files("src/core/*.cpp", "src/mod/*.cpp")
        add_includedirs("src")
        add_packages("levilamina", "rapidjson")
        after_build(function ()
            local out = path.join(os.projectdir(), "bin", "ProjectileTrajectory")
            os.mkdir(out)
            os.cp(path.join(os.projectdir(), "modmenu.json"), out)
            os.cp(path.join(os.projectdir(), "manifest.json"), out)
            if os.isfile("assets/icon.png") then os.cp("assets/icon.png", out) end
        end)
        if has_config("shape_fit") then
            add_defines("PEARL_ENABLE_SHAPE_FIT=1")
        end
        set_symbols("debug")
        if is_plat("windows") then
            set_toolchains("clang-cl")
            set_runtimes("MD")
            add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1", "LL_PLAT_C")
            add_cxflags("/utf-8")
        end
    target_end()
end
