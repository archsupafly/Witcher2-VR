param(
    [string]$ToolchainBin = (Join-Path $PSScriptRoot '..\..\..\Witcher2-VR-toolchain\mingw32\bin')
)

$ErrorActionPreference = 'Stop'
$ToolchainBin = (Resolve-Path -LiteralPath $ToolchainBin).Path
$cc = Join-Path $ToolchainBin 'i686-w64-mingw32-gcc.exe'
$cxx = Join-Path $ToolchainBin 'i686-w64-mingw32-g++.exe'
$strip = Join-Path $ToolchainBin 'strip.exe'

function Invoke-BuildTool {
    param([string]$Tool, [string[]]$Arguments)
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$(Split-Path -Leaf $Tool) exited with code $LASTEXITCODE"
    }
}

Push-Location (Join-Path $PSScriptRoot '..')
try {
    New-Item -ItemType Directory -Force -Path 'build/obj' | Out-Null
    $vrkit = 'third_party/vrkit'
    $imgui = "$vrkit/third_party/imgui"
    $minhook = 'third_party/minhook/src'
    # Match build.sh, including the game's 4-byte incoming stack alignment.
    $flags = @(
        '-O2', '-g', '-msse2', '-mfpmath=sse', '-mincoming-stack-boundary=2',
        '-D_WIN32_WINNT=0x0600', '-DWIN32_LEAN_AND_MEAN', '-DNOMINMAX', '-D_CRT_SECURE_NO_WARNINGS',
        '-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS', '-Wall', '-Wno-unused-function',
        '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-sign-compare',
        '-Wno-missing-field-initializers', '-Wno-unknown-pragmas', '-Wno-cast-function-type',
        '-Isrc', '-Ithird_party/minhook/include', '-Ithird_party/xrbridge/include',
        "-I$vrkit", "-I$imgui"
    )
    Invoke-BuildTool $cc ($flags + @('-c', 'src/vtcheck.c', '-o', 'build/obj/vtcheck.o'))

    $cppSources = @(Get-ChildItem -LiteralPath src -Filter '*.cpp' -File | ForEach-Object { "src/$($_.Name)" }) + @(
        'third_party/xrbridge/src/client/client.cpp',
        "$vrkit/vrkit_input.cpp", "$vrkit/vrkit_menu_core.cpp", "$vrkit/vrkit_options.cpp",
        "$vrkit/vrkit_menu_d3d9.cpp", "$imgui/imgui.cpp", "$imgui/imgui_draw.cpp",
        "$imgui/imgui_tables.cpp", "$imgui/imgui_widgets.cpp", "$imgui/imgui_impl_dx9.cpp"
    )
    $objects = foreach ($source in $cppSources) {
        $object = "build/obj/$([IO.Path]::GetFileNameWithoutExtension($source)).o"
        Write-Host "Compiling $source"
        Invoke-BuildTool $cxx (@('-std=c++17') + $flags + @('-include', 'src/realtime.h', '-c', $source, '-o', $object))
        $object
    }
    $objects += foreach ($source in @('buffer.c', 'hook.c', 'trampoline.c', 'hde/hde32.c')) {
        $object = "build/obj/mh_$([IO.Path]::GetFileNameWithoutExtension($source)).o"
        Invoke-BuildTool $cc ($flags + @('-c', "$minhook/$source", '-o', $object))
        $object
    }

    Invoke-BuildTool $cxx (@('-shared', '-o', 'build/xinput1_3.dll') + $objects + @(
        'src/xinput1_3.def', '-static', '-static-libgcc', '-static-libstdc++',
        '-Wl,--enable-stdcall-fixup', '-Wl,--kill-at', '-Wl,--image-base,0x6A800000',
        '-ld3d9', '-ldinput8', '-ldxguid', '-lwinmm', '-luser32', '-lshell32', '-ladvapi32', '-lole32'
    ))
    Invoke-BuildTool $strip @('-o', 'build/xinput1_3_stripped.dll', 'build/xinput1_3.dll')
    Get-ChildItem -Path 'build/*.dll'
} finally {
    Pop-Location
}
