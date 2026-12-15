[CmdletBinding()]
param(
  [string] $Qt = 'C:\Qt\6.12.0\mingw_64',
  [string] $Tools = 'C:\Qt\Tools',
  [string] $Compiler = 'mingw1310_64',
  [int] $Jobs = 3,
  [switch] $PackageOnly
)
$ErrorActionPreference = 'Stop'
$oldPath = $env:Path
Push-Location -LiteralPath $PSScriptRoot
function Invoke-BuildStep([string]$Program, [string[]]$Arguments) {
  & $Program @Arguments
  if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}
function Get-CheckedFile([string]$Url, [string]$File, [string]$Hash) {
  if (!(Test-Path -LiteralPath $File)) {
    Invoke-BuildStep 'curl.exe' @('-fsSL','--retry','2','--connect-timeout','15','--max-time','180','-o',"$File.part",$Url)
    if ((Get-FileHash -LiteralPath "$File.part" -Algorithm SHA256).Hash -ne $Hash) { throw "Wrong checksum: $File" }
    Move-Item -LiteralPath "$File.part" -Destination $File
  }
  if ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -ne $Hash) { throw "Wrong checksum: $File" }
}
function Copy-StationQuickRuntime([string]$Sdk, [string]$Destination) {
  # Only the Basic style and the QML modules used by the station and its example panels.
  # Copy individual module roots so unrelated styles and designer plugins stay in the SDK.
  $libraries = @(
    'OpenGL','Qml','QmlMeta','QmlModels','QmlWorkerScript','Quick','QuickWidgets',
    'QuickLayouts','QuickTemplates2','QuickControls2','QuickControls2Impl',
    'QuickControls2Basic','QuickControls2BasicStyleImpl','QuickShapes','QuickEffects'
  )
  foreach ($library in $libraries) {
    Copy-Item -LiteralPath "$Sdk/bin/Qt6$library.dll" -Destination $Destination -Force
  }
  $modules = @(
    'QML','QtQml','QtQml/Models','QtQml/WorkerScript','QtQuick','QtQuick/Window',
    'QtQuick/Layouts','QtQuick/Shapes','QtQuick/Effects','QtQuick/Templates','QtQuick/Controls',
    'QtQuick/Controls/impl','QtQuick/Controls/Basic','QtQuick/Controls/Basic/impl'
  )
  foreach ($module in $modules) {
    $target = Join-Path $Destination "qml/$module"
    [void](New-Item -ItemType Directory -Path $target -Force)
    Get-ChildItem -LiteralPath "$Sdk/qml/$module" -File |
      Where-Object { $_.Name -eq 'qmldir' -or $_.Extension -in '.qml','.dll','.js','.mjs' } |
      Copy-Item -Destination $target -Force
  }
  Set-Content -LiteralPath "$Destination/qt.conf" -Encoding ASCII -Value "[Paths]`nPrefix=.`nPlugins=.`nQmlImports=qml"
}
try {
  $Qt = (Resolve-Path -LiteralPath $Qt).Path
  $build = Join-Path $PSScriptRoot 'build'
  $dist = Join-Path $PSScriptRoot 'dist'
  $env:Path = "$Tools\CMake_64\bin;$Tools\Ninja;$Tools\$Compiler\bin;$Qt\bin;$oldPath"
  [void](New-Item -ItemType Directory -Path $build -Force)
  Get-CheckedFile 'https://github.com/duckdb/duckdb/releases/download/v1.5.5/libduckdb-windows-amd64.zip' 'build/libduckdb.zip' '8375EB1FCF2212E8A0817950354815D4DDE9DD383C2D9FA7B8975B71E278C1BD'
  Get-CheckedFile 'https://raw.githubusercontent.com/duckdb/duckdb/v1.5.5/LICENSE' 'build/DuckDB-LICENSE.txt' '7E17FD31249FA875CB3B1C5E05C6C3E99B75509F6A2804CA176C217834DE1DCB'
  foreach ($part in 'duckdb.h','duckdb.dll') {
    if (!(Test-Path "build/$part")) { Invoke-BuildStep 'tar.exe' @('-xf','build/libduckdb.zip','-C','build',$part) }
  }
  $serial = $Qt
  if (!(Test-Path "$serial/lib/cmake/Qt6SerialPort/Qt6SerialPortConfig.cmake")) {
    $ver = & "$Qt/bin/qmake.exe" -query QT_VERSION
    if ($ver -ne '6.12.0') { throw "Install the matching Qt Serial Port component for Qt $ver first." }
    $serial = Join-Path $build 'serial-sdk'
    Get-CheckedFile 'https://codeload.github.com/qt/qtserialport/zip/refs/tags/v6.12.0' 'build/serial.zip' '30258E13AEC47756A687C482B73E9EAAAE1F33466735EDEE6E85B8AB7BBACCE5'
    if (!(Test-Path 'build/qtserialport-6.12.0/CMakeLists.txt')) { Invoke-BuildStep 'tar.exe' @('-xf','build/serial.zip','-C','build') }
    if (!(Test-Path "$serial/lib/cmake/Qt6SerialPort/Qt6SerialPortConfig.cmake")) {
      Invoke-BuildStep 'cmake.exe' @('-S','build/qtserialport-6.12.0','-B','build/serial-build','-G','Ninja',"-DCMAKE_PREFIX_PATH=$Qt","-DCMAKE_INSTALL_PREFIX=$serial",'-DCMAKE_BUILD_TYPE=Release','-DQT_BUILD_TESTS=OFF','-DQT_BUILD_EXAMPLES=OFF','-DQT_BUILD_DOCS=OFF')
      Invoke-BuildStep 'cmake.exe' @('--build','build/serial-build','-j',"$Jobs")
      Invoke-BuildStep 'cmake.exe' @('--install','build/serial-build','--prefix',$serial)
    }
    $env:Path = "$serial\bin;$env:Path"
  }
  $net=$Qt
  if (!(Test-Path "$Qt/lib/cmake/Qt6HttpServer/Qt6HttpServerConfig.cmake") -or !(Test-Path "$Qt/lib/cmake/Qt6WebSockets/Qt6WebSocketsConfig.cmake")) {
    if ((& "$Qt/bin/qmake.exe" -query QT_VERSION) -ne "6.12.0") { throw "Install Qt WebSockets and HttpServer matching your Qt kit" }
    $net=Join-Path $build 'net-sdk'
    foreach ($module in 'qtwebsockets','qthttpserver') {
      $ws=$module -eq 'qtwebsockets'
      $name=if($ws){'WebSockets'}else{'HttpServer'}
      if (Test-Path "$net/bin/Qt6$name.dll") {continue}
      $sha=if($ws){'16D48C31D480B38ABBE7227ABB190D0979DD0B7DC5F8A7FFB04F484C3F8E6E30'}else{'BA9AFD50F8B8EA38D758C3964D37A87B5F9C3BD18A81520C01CE74E31DB856AF'}
      Get-CheckedFile "https://codeload.github.com/qt/$module/zip/refs/tags/v6.12.0" "build/$module.zip" $sha
      Invoke-BuildStep 'tar.exe' @('-xf',"build/$module.zip",'-C','build')
      $out="build/$module-native-build"
      $argsNet=@('-S',"build/$module-6.12.0",'-B',$out,'-G','Ninja',"-DCMAKE_PREFIX_PATH=$net;$Qt","-DCMAKE_INSTALL_PREFIX=$net",'-DCMAKE_BUILD_TYPE=Release','-DQT_BUILD_TESTS=OFF','-DQT_BUILD_EXAMPLES=OFF','-DQT_BUILD_DOCS=OFF')
      if(!$ws){$argsNet+=@("-DQt6WebSockets_DIR=$net/lib/cmake/Qt6WebSockets","-DQt6WebSocketsPrivate_DIR=$net/lib/cmake/Qt6WebSocketsPrivate")}
      Invoke-BuildStep 'cmake.exe' $argsNet
      Invoke-BuildStep 'cmake.exe' @('--build',$out,'-j',"$Jobs")
      Invoke-BuildStep 'cmake.exe' @('--install',$out,'--prefix',$net)
    }
    $env:Path="$net\bin;$env:Path"
  }
  if (!$PackageOnly) {
    Invoke-BuildStep 'cmake.exe' @('-S','.','-B','build','-G','Ninja','-DCMAKE_BUILD_TYPE=Release',"-DCMAKE_PREFIX_PATH=$net;$serial;$Qt","-DQt6WebSockets_DIR=$net/lib/cmake/Qt6WebSockets","-DQt6HttpServer_DIR=$net/lib/cmake/Qt6HttpServer","-DQt6SerialPort_DIR=$serial/lib/cmake/Qt6SerialPort")
    Invoke-BuildStep 'cmake.exe' @('--build','build','-j',"$Jobs")
    try {
      Invoke-BuildStep 'ctest.exe' @('--test-dir','build','--output-on-failure')
    } catch {
      Get-ChildItem -LiteralPath build -Filter "qt-*.txt" | ForEach-Object { Get-Content -LiteralPath $_.FullName -Tail 25 }
      throw
    }
  }
  Invoke-BuildStep 'cmake.exe' @('--install','build','--prefix',$dist)
  # windeployqt assumes every Qt module is in the system SDK, even a local SerialPort.
  foreach ($dll in 'Qt6Core','Qt6Gui','Qt6Network','Qt6Sql','Qt6Widgets','libgcc_s_seh-1','libstdc++-6','libwinpthread-1') {
    Copy-Item -LiteralPath "$Qt/bin/$dll.dll" -Destination $dist -Force
  }
  foreach($dll in 'Qt6WebSockets','Qt6HttpServer'){Copy-Item -LiteralPath "$net/bin/$dll.dll" -Destination $dist -Force}
  Copy-Item -LiteralPath "$serial/bin/Qt6SerialPort.dll" -Destination $dist -Force
  foreach ($plugin in 'platforms/qwindows.dll','imageformats/qjpeg.dll','sqldrivers/qsqlite.dll','tls/qschannelbackend.dll','styles/qmodernwindowsstyle.dll') {
    if ($plugin.StartsWith('styles/') -and !(Test-Path "$Qt/plugins/$plugin")) { continue }
    [void](New-Item -ItemType Directory -Path (Split-Path -Parent "$dist/$plugin") -Force)
    Copy-Item -LiteralPath "$Qt/plugins/$plugin" -Destination "$dist/$plugin" -Force
  }
  if (Test-Path -LiteralPath "$Qt/translations/qtbase_zh_CN.qm") {
    [void](New-Item -ItemType Directory -Path "$dist/translations" -Force)
    Copy-Item -LiteralPath "$Qt/translations/qtbase_zh_CN.qm" -Destination "$dist/translations" -Force
  }
  Copy-StationQuickRuntime -Sdk $Qt -Destination $dist
  if (Test-Path -LiteralPath 'examples') {
    [void](New-Item -ItemType Directory -Path "$dist/examples" -Force)
    Get-ChildItem -LiteralPath 'examples' -File |
      Where-Object { $_.Extension -eq '.qml' -or $_.Name -eq 'README.md' } |
      Copy-Item -Destination "$dist/examples" -Force
    foreach ($sample in 'DriveDemo','OverviewDemo','WidgetsDemo') {
      $sampleDir = Join-Path "$dist/examples" $sample
      [void](New-Item -ItemType Directory -Path $sampleDir -Force)
      Copy-Item -LiteralPath "examples/$sample/$sample.psproj","examples/$sample/points.json","examples/$sample/layout.json" -Destination $sampleDir -Force
      foreach ($subdir in 'HMI','HMI/qml','HMI/widgets') {
        $sourceDir = Join-Path "examples/$sample" $subdir
        if (!(Test-Path -LiteralPath $sourceDir -PathType Container)) { continue }
        $targetDir = Join-Path $sampleDir $subdir
        [void](New-Item -ItemType Directory -Path $targetDir -Force)
        Get-ChildItem -LiteralPath $sourceDir -File |
          Where-Object { $_.Extension -in '.json','.qml' } |
          Copy-Item -Destination $targetDir -Force
      }
    }
  }
  if (Test-Path -LiteralPath 'widgets/README.md') {
    Copy-Item -LiteralPath 'widgets/README.md' -Destination "$dist/widgets" -Force
  }
  Copy-Item -LiteralPath 'build/DuckDB-LICENSE.txt' -Destination $dist -Force
  Copy-Item -LiteralPath 'README.md','API.md' -Destination $dist -Force
  $catalog = Get-Content -LiteralPath 'src/provider_catalog.inc' -Raw
  $notice = $catalog.Substring(0,$catalog.IndexOf('*/')+2)
  Set-Content -LiteralPath "$dist/pi-ai-LICENSE.txt" -Value $notice -Encoding utf8
  if (Test-Path 'build/qtserialport-6.12.0/LICENSES') {
    foreach ($license in 'LGPL-3.0-only.txt','GPL-3.0-only.txt') {
      Copy-Item -LiteralPath "build/qtserialport-6.12.0/LICENSES/$license" -Destination $dist -Force
    }
  }
  $env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
  $oldQmlPath=$env:QML_IMPORT_PATH
  $oldQml2Path=$env:QML2_IMPORT_PATH
  $oldPluginPath=$env:QT_PLUGIN_PATH
  try {
    $env:QML_IMPORT_PATH=$null
    $env:QML2_IMPORT_PATH=$null
    $env:QT_PLUGIN_PATH=$null
    $check = Start-Process -FilePath "$dist\ProbeStation.exe" -ArgumentList '--self-test' -WindowStyle Hidden -WorkingDirectory $dist -Wait -PassThru
  } finally {
    $env:QML_IMPORT_PATH=$oldQmlPath
    $env:QML2_IMPORT_PATH=$oldQml2Path
    $env:QT_PLUGIN_PATH=$oldPluginPath
  }
  if ($check.ExitCode -ne 0) { throw "Portable startup failed ($($check.ExitCode))" }
  Write-Host "Built and verified $dist\ProbeStation.exe"
} finally {
  $env:Path=$oldPath
  Pop-Location
}
