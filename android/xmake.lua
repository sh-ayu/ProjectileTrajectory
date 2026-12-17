add_rules("mode.debug", "mode.release")
set_policy("package.requires_lock", true)

if is_plat("android") then
    set_allowedarchs("android|arm64-v8a")
    package("preloader")
        set_homepage("https://github.com/LiteLDev/preloader-android")
        set_description("Preloader Android")
        add_urls("https://github.com/LiteLDev/preloader-android.git")
        add_versions("main", "main")
        add_deps("cmake")
        on_install("android", function (package)
            import("package.tools.cmake").install(package)
        end)
    package_end()
    add_requires("preloader", "fmt", "nlohmann_json")
    target("ProjectileTrajectory")
        set_kind("shared")
        set_languages("c++20")
        set_runtimes("c++_shared")
        add_files("src/AndroidMod.cpp", "../src/core/pearl_sim.cpp")
        add_includedirs("../src")
        add_packages("preloader", "fmt", "nlohmann_json")
        add_links("log", "dl")
        add_cxxflags("-Wall", "-Wextra", "-fexceptions", "-fvisibility=hidden")
        -- Inactive detours remain pass-through on disable/unload; never rewrite
        -- a live prologue during shutdown or unmap these callbacks.
        add_shflags("-Wl,-z,max-page-size=16384", "-Wl,--no-undefined", "-Wl,-z,nodelete", {force = true})
        after_build(function (target)
            os.vrunv("python", {path.join(os.projectdir(), "scripts", "package.py"), target:targetfile()})
            os.vrunv("python", {path.join(os.projectdir(), "scripts", "verify.py"),
                                path.join(path.directory(target:targetfile()), "ProjectileTrajectory.mcmod")})
        end)
    target_end()
else
    add_requires("nlohmann_json v3.12.0")
    for _, item in ipairs({
        {"AndroidTrajectoryTest", "tests/AndroidTrajectoryTest.cpp"},
        {"PearlCoreTest", "../tests/test_pearl.cpp"},
        {"OverlayBudgetTest", "../tests/test_overlay_budget.cpp"}
    }) do
        target(item[1])
            set_kind("binary")
            set_languages("c++20")
            set_default(true)
            add_includedirs("src", "../src")
            add_files(item[2], "../src/core/pearl_sim.cpp")
            add_packages("nlohmann_json")
            add_tests("default")
            if is_plat("windows") then
                add_defines("NOMINMAX")
                add_cxflags("/utf-8", "/W4")
            else
                add_cxxflags("-Wall", "-Wextra")
            end
        target_end()
    end
end
