# Instala Duna (o la actualiza) en Windows desde el ultimo release, sin permisos de administrador:
#
#   irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
#
# Deja el paquete en %LOCALAPPDATA%\Duna y agrega su bin al PATH del usuario.
# Comprueba la suma SHA-256 y que dunac ande antes de reemplazar lo que hubiera.
#
#   $env:DUNA_UNINSTALL = 1           la quita
#   $env:DUNA_VERSION = '0.14.3'      instala esa version en vez de la ultima
#   $env:DUNA_HOME = 'C:\carpeta'     donde va el paquete
#
# Este archivo es solo ASCII: Windows PowerShell 5.1 lee mal el UTF-8 sin BOM.

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'  # la barra hace muy lenta la descarga en 5.1
    $repo = 'https://github.com/xace-subnormal/duna-lang'
    $es = (Get-UICulture).TwoLetterISOLanguageName -eq 'es'
    if ($env:DUNA_LANG) { $es = $env:DUNA_LANG -like 'es*' }
    function Texto($a, $b) { if ($es) { $a } else { $b } }

    # El PATH del usuario, sin expandir sus variables (%USERPROFILE%...).
    function Cambiar-Path([scriptblock]$cambio) {
        $k = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey('Environment')
        try {
            $viejo = [string]$k.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
            $nuevo = (& $cambio @($viejo -split ';' | Where-Object { $_ })) -join ';'
            if ($nuevo -eq $viejo) { return }
            $k.SetValue('Path', $nuevo, 'ExpandString')
        } finally { $k.Close() }
        # Avisa a Windows del cambio, para que lo vean las terminales nuevas.
        [Environment]::SetEnvironmentVariable('DUNA_AVISO', '1', 'User')
        [Environment]::SetEnvironmentVariable('DUNA_AVISO', $null, 'User')
    }

    $casa = $env:DUNA_HOME
    if (-not $casa) { $casa = Join-Path $env:LOCALAPPDATA 'Duna' }
    $casa = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($casa).TrimEnd('\')
    $bin = Join-Path $casa 'bin'
    $dunac = Join-Path $bin 'dunac.exe'

    # Solo se reemplaza o borra una instalacion de Duna.
    if ((Test-Path -LiteralPath $casa) -and -not (Test-Path -LiteralPath $dunac)) {
        throw (Texto "$casa existe y no contiene Duna; elige otra carpeta con DUNA_HOME" `
                     "$casa exists and does not contain Duna; choose another folder with DUNA_HOME")
    }

    if ($env:DUNA_UNINSTALL) {
        if (Test-Path -LiteralPath $casa) { Remove-Item -LiteralPath $casa -Recurse -Force }
        Cambiar-Path { param($p) $p | Where-Object { $_ -ne $bin } }
        Write-Host (Texto 'Duna desinstalada.' 'Duna uninstalled.')
        return
    }

    if (-not [Environment]::Is64BitOperatingSystem) {
        throw (Texto 'Duna necesita Windows de 64 bits' 'Duna needs 64-bit Windows')
    }
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $ver = $env:DUNA_VERSION
    if (-not $ver) {
        # Por la redireccion de /releases/latest: la API limita las consultas por IP.
        $pedido = [Net.WebRequest]::Create("$repo/releases/latest")
        $pedido.AllowAutoRedirect = $false
        $respuesta = $pedido.GetResponse()
        $ver = ($respuesta.Headers['Location'] -split '/tag/')[-1]
        $respuesta.Close()
    }
    $ver = $ver -replace '^v', ''
    $n = "duna-jit-$ver-windows-x86_64"
    $url = "$repo/releases/download/v$ver"

    # Al lado del destino, para que el cambio final sea en el mismo disco.
    $tmp = "$casa.$([IO.Path]::GetRandomFileName())"
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        Write-Host (Texto "Descargando Duna $ver (windows-x86_64)..." "Downloading Duna $ver (windows-x86_64)...")
        $zip = Join-Path $tmp 'duna.zip'
        $sumas = Join-Path $tmp 'sumas.txt'
        Invoke-WebRequest -UseBasicParsing "$url/$n.zip" -OutFile $zip
        Invoke-WebRequest -UseBasicParsing "$url/SHA256SUMS-jit-$ver.txt" -OutFile $sumas
        $esperada = Get-Content -LiteralPath $sumas | ForEach-Object {
            $suma, $archivo = $_ -split '\s+', 2
            if ($archivo -eq "$n.zip") { $suma }
        }
        if (-not $esperada -or (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $esperada) {
            throw (Texto 'la suma SHA-256 de la descarga no coincide' "the download's SHA-256 sum does not match")
        }

        Expand-Archive -LiteralPath $zip -DestinationPath $tmp
        $nueva = Join-Path $tmp $n
        $version = & (Join-Path $nueva 'bin\dunac.exe') --version
        if ($LASTEXITCODE -ne 0) {
            throw (Texto 'este dunac no corre en tu sistema' 'this dunac does not run on your system')
        }

        $anterior = Join-Path $tmp 'anterior'
        if (Test-Path -LiteralPath $casa) { Move-Item -LiteralPath $casa -Destination $anterior }
        try { Move-Item -LiteralPath $nueva -Destination $casa }
        catch {
            if (Test-Path -LiteralPath $anterior) { Move-Item -LiteralPath $anterior -Destination $casa }
            throw
        }
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    }

    Cambiar-Path { param($p) @($bin) + @($p | Where-Object { $_ -ne $bin }) }
    if (($env:Path -split ';') -notcontains $bin) { $env:Path = "$bin;$env:Path" }

    Write-Host (Texto "Listo: $version, en $casa" "Done: $version, in $casa")
    Write-Host ''
    Write-Host (Texto 'Prueba un ejemplo:' 'Try an example:')
    Write-Host "  dunac jit `"$casa\examples\hola.duna`""
    Write-Host ''
    Write-Host (Texto 'dunac run y dunac build necesitan el gcc de MSYS2 (UCRT64); dunac jit no.' `
                      "dunac run and dunac build need MSYS2's gcc (UCRT64); dunac jit does not.")
}
