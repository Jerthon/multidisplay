# Vida do instalador em um Windows de verdade: instala, usa com aparelhos simulados, atualiza e remove.
# Aceita o driver sem perguntar, cria telas e mexe nos ajustes: só roda, com CI=1, em um Windows descartável.
# Uso: lifecycle.ps1 -Pacotes <pasta com atual, seguinte e ensaio>
param([Parameter(Mandatory)] [string]$Pacotes)

if (-not $env:CI) { Write-Host 'Este ensaio muda o Windows inteiro. Rode-o só, com CI=1, em um descartável.'; exit 2 }
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$Pacotes = (Resolve-Path $Pacotes).Path
$ensaio = Join-Path $Pacotes 'ensaio'
$fotos = New-Item -ItemType Directory -Force (Join-Path $Pacotes 'fotos')
$pasta = Join-Path $env:ProgramFiles 'MultiDisplay'
$registro = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\MultiDisplay'
$camera = 'HKLM:\Software\Classes\CLSID\{823BF15D-55D0-4C0D-8CDC-36A2B8552220}'
$atalho = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\MultiDisplay.lnk'
$ajustes = Join-Path $env:LOCALAPPDATA 'MultiDisplay\settings.json'
$script:falhas = 0

# A ação diz se deu certo no último valor que devolve. O resto só aparece quando ela falha.
function Conferir([string]$Texto, [scriptblock]$Acao) {
    $relogio = [Diagnostics.Stopwatch]::StartNew()
    try { $saida = @(& $Acao) } catch { $saida = @("$_", $_.ScriptStackTrace, $false) }
    $bom = $saida.Count -gt 0 -and $saida[-1] -is [bool] -and $saida[-1]
    $marca = if ($bom) { '[ok]   ' } else { '[FALHA]' }
    Write-Host ('{0} {1} ({2} s)' -f $marca, $Texto, [int]$relogio.Elapsed.TotalSeconds)
    if ($bom) { return }
    $script:falhas++
    $saida | Select-Object -SkipLast 1 | Select-Object -Last 40 | Out-Host
}

# Roda até o fim, com o que for preciso para os programas do Qt acharem as bibliotecas instaladas.
function Rodar([string]$Programa, [string[]]$Argumentos = @(), [int]$Limite = 120) {
    $nome = [IO.Path]::GetFileNameWithoutExtension($Programa)
    $saida = Join-Path $env:TEMP "$nome-$([guid]::NewGuid()).log"
    $opcoes = @{ FilePath = $Programa; NoNewWindow = $true; PassThru = $true; WorkingDirectory = $ensaio
        RedirectStandardOutput = $saida; RedirectStandardError = "$saida.erro" }
    if ($Argumentos) { $opcoes.ArgumentList = $Argumentos }
    $processo = Start-Process @opcoes
    $null = $processo.Handle # sem isto, o código de saída se perde
    if (-not $processo.WaitForExit($Limite * 1000)) { $processo.Kill($true); $processo.WaitForExit() }
    [pscustomobject]@{ Codigo = $processo.ExitCode; Texto = @(Get-Content $saida, "$saida.erro" -Encoding utf8) }
}
function Programa([string]$Nome, [string[]]$Argumentos = @()) { Rodar (Join-Path $pasta "$Nome.exe") $Argumentos 30 }

function Esperar([scriptblock]$Pronto, [int]$Segundos = 30) {
    for ($i = 0; $i -lt $Segundos * 4; $i++) {
        if (& $Pronto) { return $true }
        Start-Sleep -Milliseconds 250
    }
    $false
}

function Instalar([string]$Versao) {
    $arquivo = (Get-ChildItem (Join-Path $Pacotes $Versao) -Filter 'MultiDisplay-*.exe').FullName
    $r = Rodar $arquivo @('/S') 240
    "saída $($r.Codigo)"
    $r.Codigo -eq 0
}
function DriverInstalado { [bool](Get-WindowsDriver -Online | Where-Object OriginalFileName -Like '*\mttvdd.inf') }
function AgenteResponde { (Programa 'multidisplayctl' 'estado').Codigo -eq 0 }

function Fotografar([string]$Nome) {
    Add-Type -AssemblyName System.Windows.Forms, System.Drawing
    $area = [Windows.Forms.SystemInformation]::VirtualScreen
    $imagem = [Drawing.Bitmap]::new($area.Width, $area.Height)
    [Drawing.Graphics]::FromImage($imagem).CopyFromScreen($area.Location, [Drawing.Point]::Empty, $area.Size)
    $imagem.Save((Join-Path $fotos "$Nome.png"))
}

# ---- O Windows ----
Write-Host "Windows $([Environment]::OSVersion.Version), sessão $((Get-Process -Id $PID).SessionId)"
Get-CimInstance Win32_VideoController | Format-Table Name, DriverVersion, CurrentHorizontalResolution -AutoSize | Out-Host
# Os Windows para servidores vêm sem os codecs, que o de casa traz.
if (Get-Command Install-WindowsFeature -ErrorAction Ignore) {
    Install-WindowsFeature Server-Media-Foundation | Format-List Success, RestartNeeded, FeatureResult | Out-Host
}
# As máquinas do GitHub negam o microfone e a câmera a todos os programas.
foreach ($sensor in 'microphone', 'webcam') {
    foreach ($chave in '', '\NonPackaged') {
        $lugar = "HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\$sensor$chave"
        $null = New-Item -Force $lugar
        Set-ItemProperty $lugar Value Allow
    }
}
# Quem instala diz ao Windows que confia em quem assinou o driver. Aqui não há quem responda.
$assinatura = Join-Path $env:TEMP 'driver'
& 7z e "-o$assinatura" (Get-ChildItem (Join-Path $Pacotes 'atual') -Filter '*.exe').FullName -r MttVDD.cat -y | Out-Null
$quem = (Get-AuthenticodeSignature (Join-Path $assinatura 'MttVDD.cat')).SignerCertificate
Write-Host "Driver assinado por $($quem.Subject)"
Export-Certificate -Cert $quem -FilePath "$assinatura\quem.cer" | Out-Null
Import-Certificate -FilePath "$assinatura\quem.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

# ---- Instalação ----
Conferir 'instala sem perguntas' { Instalar 'atual' }
Conferir 'tudo está na pasta, com as licenças de terceiros' {
    $faltam = 'multidisplay.exe', 'multidisplay-agent.exe', 'multidisplayctl.exe', 'multidisplay-service.exe',
        'multidisplay-camera.dll', 'desinstalar.exe', 'driver\MttVDD.inf', 'licencas\multidisplay.txt',
        'licencas\bibliotecas.txt' | Where-Object { -not (Test-Path (Join-Path $pasta $_)) }
    $faltam
    -not $faltam
}
Conferir 'o Windows conhece o programa' { (Get-ItemProperty $registro).DisplayName -eq 'MultiDisplay' }
Conferir 'há um atalho no menu Iniciar' { Test-Path $atalho }
Conferir 'o serviço da tela existe, parado' { (Get-Service MultiDisplayTela).Status -eq 'Stopped' }
Conferir 'o driver da tela está instalado' { DriverInstalado }
Conferir 'a câmera está registrada' {
    (Get-ItemProperty "$camera\InprocServer32").'(default)' -eq (Join-Path $pasta 'multidisplay-camera.dll')
}
Conferir 'o firewall só abre a porta do agente para a rede local' {
    $regra = Get-NetFirewallRule -DisplayName MultiDisplay
    $regra | Out-String
    $de = ($regra | Get-NetFirewallAddressFilter).RemoteAddress
    $para = ($regra | Get-NetFirewallApplicationFilter).Program
    "de $de para $para"
    $de -eq 'LocalSubnet' -and $para -eq (Join-Path $pasta 'multidisplay-agent.exe')
}
Conferir 'o agente diz a versão' {
    $r = Programa 'multidisplay-agent' '--versao'
    $r.Texto
    $r.Codigo -eq 0
}

# ---- Testes automáticos, agora no Windows de verdade ----
$env:PATH = "$pasta;$env:PATH"
# Os programas de ensaio ficam em outra pasta, e é por aqui que acham as partes do Qt instaladas.
"[Paths]`nPrefix=$($pasta -replace '\\', '/')`nPlugins=plugins`nQmlImports=qml" |
    Set-Content (Join-Path $ensaio 'qt.conf')
$env:QT_QPA_FONTDIR = Join-Path $env:WINDIR 'Fonts'
$env:QT_QUICK_BACKEND = 'software'
$env:QT_FORCE_STDERR_LOGGING = '1'
foreach ($teste in Get-ChildItem $ensaio -Filter '*_tests.exe') {
    Conferir "$($teste.BaseName) passa" {
        $env:QT_QPA_PLATFORM = if ($teste.BaseName -eq 'ui_tests') { 'offscreen' } else { $null }
        $r = Rodar $teste.FullName @() 240
        "saída $($r.Codigo)"
        $r.Texto | Select-String -NotMatch '^\[( RUN |       OK |---|info\])|^PASS |^\s*$'
        $r.Texto | Select-String 'SKIPPED|^SKIP' | ForEach-Object { Write-Host "        $_" }
        $r.Codigo -eq 0
    }
}
$env:QT_QPA_PLATFORM = $null

# ---- O programa ----
Conferir 'a janela abre e chama o agente' {
    Start-Process (Join-Path $pasta 'multidisplay.exe')
    Esperar { AgenteResponde }
}
Start-Sleep 5
Fotografar 'janela'
Conferir 'o agente fecha quando pedem' {
    Stop-Process -Name multidisplay -Force
    (Programa 'multidisplayctl' 'encerrar').Codigo -eq 0 -and (Esperar { -not (Get-Process multidisplay-agent -ErrorAction Ignore) })
}
Conferir 'uma sessão inteira, com dois aparelhos simulados' {
    $env:QT_PLUGIN_PATH = Join-Path $pasta 'plugins'
    $r = Rodar (Join-Path $ensaio 'session_probe.exe') @() 600
    $env:QT_PLUGIN_PATH = $null
    # Este ensaio tem as próprias conferências, e todas interessam.
    $r.Texto | Out-Host
    Fotografar 'sessao'
    "saída $($r.Codigo)"
    $r.Codigo -eq 0
}
Conferir 'sem telas, o serviço para sozinho' { Esperar { (Get-Service MultiDisplayTela).Status -eq 'Stopped' } }

# ---- Atualização ----
$null = New-Item -ItemType Directory -Force (Split-Path $ajustes)
'{"displayName":"PC de ensaio"}' | Set-Content $ajustes
$antes = (Get-ItemProperty $registro).DisplayVersion
Start-Process (Join-Path $pasta 'multidisplay.exe')
$null = Esperar { AgenteResponde }
Conferir 'atualiza com o programa aberto' { Instalar 'seguinte' }
Conferir 'a versão mudou' {
    $depois = (Get-ItemProperty $registro).DisplayVersion
    "$antes -> $depois"
    $depois -ne $antes
}
Conferir 'o driver e o serviço continuam' { (DriverInstalado) -and [bool](Get-Service MultiDisplayTela -ErrorAction Ignore) }
Conferir 'o agente antigo saiu' { -not (Get-Process multidisplay-agent -ErrorAction Ignore) }
Conferir 'os ajustes da pessoa continuam' { [bool](Select-String -Quiet 'PC de ensaio' $ajustes) }

# ---- Remoção ----
Conferir 'remove' { (Rodar (Join-Path $pasta 'desinstalar.exe') @('/S') 120).Codigo -eq 0 }
Conferir 'a pasta some' { Esperar { -not (Test-Path $pasta) } }
Conferir 'o serviço, o driver e a regra do firewall somem' {
    $sobras = @(
        if (Get-Service MultiDisplayTela -ErrorAction Ignore) { 'serviço' }
        if (DriverInstalado) { 'driver' }
        if (Get-NetFirewallRule -DisplayName MultiDisplay -ErrorAction Ignore) { 'firewall' }
        if (Get-PnpDevice -InstanceId 'SWD\MULTIDISPLAY\*' -ErrorAction Ignore) { 'tela' }
    )
    $sobras
    -not $sobras
}
Conferir 'o registro e o atalho somem' {
    -not ((Test-Path $registro) -or (Test-Path $camera) -or (Test-Path $atalho) -or (Test-Path 'HKLM:\SOFTWARE\MultiDisplay'))
}
Conferir 'os ajustes da pessoa não são apagados' { [bool](Select-String -Quiet 'PC de ensaio' $ajustes) }
Write-Host "$script:falhas falha(s)"
exit [int]($script:falhas -gt 0)
