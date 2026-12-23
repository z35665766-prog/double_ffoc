$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $root
try {
    $template = Join-Path $root 'build/double_ffoc/builder.params'
    if (-not (Test-Path -LiteralPath $template)) {
        throw 'Build the normal EIDE configuration once to generate build/double_ffoc/builder.params.'
    }
    $base = Get-Content -LiteralPath $template -Raw | ConvertFrom-Json
    if ($base.toolchain -ne 'AC5') { throw 'This build uses the project ARM Compiler 5 toolchain.' }
    $builder = Join-Path $base.env.EIDE_BUILDER_DIR 'unify_builder.dll'
    $fromelf = Join-Path $base.toolchainLocation 'bin/fromelf.exe'
    $python = $base.env.EIDE_PY3_CMD
    # The open EIDE window can leave an older generated source list on disk.
    $manifest = Get-Content -LiteralPath '.eide/eide.yml'
    $coreSources = $manifest | ForEach-Object {
        if ($_ -match '^\s*- path: (Core/.+\.c)$') { $Matches[1] }
    }
    # Older open EIDE sessions can overwrite the newly added capture module entry.
    $coreSources = @(@($coreSources) + 'Core/Storage/commutation_log.c' | Select-Object -Unique)
    $coreIncludes = $manifest | ForEach-Object {
        if ($_ -match '^\s*- (Core/[^\s]+)$') { $Matches[1] }
    }
    $appSources = @($base.sourceList | Where-Object { $_ -notmatch '^Core[/\\]' }) + @($coreSources) + @(
        'Bootloader/boot_storage.c',
        'Core/OTA/ota_task.c',
        'Core/OTA/ota_sha256.c'
    )
    $bootSources = @(
        'Bootloader/boot_main.c',
        'Bootloader/boot_storage.c',
        'MDK-ARM/startup_stm32h750xx.s',
        'Core/Platform/system_stm32h7xx.c',
        'Core/Peripherals/spi.c',
        'Core/Storage/w25q128.c'
    ) + @($base.sourceList | Where-Object {
        $_ -match '/stm32h7xx_hal(?:_cortex|_dma|_dma_ex|_gpio|_rcc|_rcc_ex|_spi|_spi_ex)?\.c$'
    })

    function Build-Profile([string]$name, [string]$scatter, [string[]]$sources, [string[]]$defines) {
        $profile = Get-Content -LiteralPath $template -Raw | ConvertFrom-Json
        $out = "build/$name"
        [void](New-Item -ItemType Directory -Path $out -Force)
        $profile.name = $name
        $profile.target = $name
        $profile.dumpPath = $out
        $profile.outDir = $out
        $profile.rom = if ($scatter -eq 'Bootloader/app_sram.sct') { 0x40000 } else { 0x20000 }
        $profile.sourceList = $sources
        $profile.incDirs = @($coreIncludes) + @($profile.incDirs | Where-Object { $_ -notmatch '^Core[/\\]' }) + @('Bootloader')
        $profile.defines = @($profile.defines) + $defines
        $profile.options.linker.'link-scatter' = @((Join-Path $root $scatter).Replace('\', '/'))
        $profile.env.ProjectName = $name
        $profile.env.ConfigName = $name
        $profile.env.OutDirBase = $out
        $profile.env.OutDir = Join-Path $root $out
        $profile.env.ExecutableName = Join-Path $root "$out/$name"
        $params = Join-Path $root "$out/builder.params"
        [IO.File]::WriteAllText($params, ($profile | ConvertTo-Json -Depth 25))
        & dotnet --roll-forward Major $builder -p $params --no-color
        if ($LASTEXITCODE) { throw "Build failed for $name." }
    }

    $sramDefines = @('USER_VECT_TAB_ADDRESS', 'VECT_TAB_SRAM', 'DATA_IN_D2_SRAM')
    Build-Profile 'ota_app' 'Bootloader/app_sram.sct' $appSources ($sramDefines + 'OTA_APP')
    Build-Profile 'bootloader' 'Bootloader/boot_flash.sct' $bootSources @('BOOT_STAGE')
    Build-Profile 'provision' 'Bootloader/boot_provision.sct' $bootSources @('BOOT_STAGE', 'BOOT_PROVISION')
    & $fromelf --bincombined '--output=build/ota_app/ota_app.bin' 'build/ota_app/ota_app.axf'
    if ($LASTEXITCODE) { throw 'Could not export the SRAM application binary.' }
    & $python -B 'tools/pack_boot_image.py' 'build/ota_app/ota_app.bin' 'build/ota_app/ota_app.slot'
    if ($LASTEXITCODE) { throw 'The SRAM application vectors did not pass validation.' }
} finally {
    Pop-Location
}
