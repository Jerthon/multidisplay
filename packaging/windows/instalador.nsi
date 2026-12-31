; Instalador do MultiDisplay para o Windows, chamado por instalador.cmake com:
;   VERSAO    a versão do programa
;   ARQUIVOS  a pasta com tudo o que vai para o computador
;   LATERAL   a imagem ao lado do texto
;   SAIDA     o instalador a gerar
Unicode true
Target amd64-unicode
SetCompressor /SOLID lzma
ManifestDPIAware true
RequestExecutionLevel admin

!include FileFunc.nsh
!include LogicLib.nsh
!include MUI2.nsh
!include WinVer.nsh
!include x64.nsh

!define REGISTRO "Software\Microsoft\Windows\CurrentVersion\Uninstall\MultiDisplay"
; A mesma identificação de kCameraClassText, em camera_source.hpp.
!define CAMERA "Software\Classes\CLSID\{823BF15D-55D0-4C0D-8CDC-36A2B8552220}"
!define REGRA 'advfirewall firewall'

Name "MultiDisplay"
OutFile "${SAIDA}"
; Sem escolha de pasta: o serviço e a câmera rodam com privilégios, e por isso só podem ficar onde apenas
; administradores escrevem.
InstallDir "$PROGRAMFILES64\MultiDisplay"
BrandingText "MultiDisplay ${VERSAO}"
VIProductVersion "${VERSAO}.0"
VIAddVersionKey /LANG=0 ProductName "MultiDisplay"
VIAddVersionKey /LANG=0 ProductVersion "${VERSAO}"
VIAddVersionKey /LANG=0 FileVersion "${VERSAO}"
VIAddVersionKey /LANG=0 FileDescription "Instalador do MultiDisplay"
VIAddVersionKey /LANG=0 LegalCopyright "Copyright 2026 Jerthon. Licença Apache 2.0."

!define MUI_ICON "..\..\assets\icones\multidisplay.ico"
!define MUI_UNICON "..\..\assets\icones\multidisplay.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${LATERAL}"
!define MUI_WELCOMEPAGE_TITLE "Instalar o MultiDisplay ${VERSAO}"
!define MUI_WELCOMEPAGE_TEXT "Seu celular ou tablet vira uma segunda tela deste computador.$\r$\n$\r$\nCom o programa vai o Virtual Display Driver, que cria essa tela no Windows. Durante a instalação, o Windows pergunta se você confia em quem o assinou, a SignPath Foundation: escolha Instalar.$\r$\n$\r$\nO firewall do Windows passa a aceitar os aparelhos da mesma rede."
!define MUI_FINISHPAGE_TITLE "Tudo pronto"
!define MUI_FINISHPAGE_TEXT "Instale também o aplicativo no celular ou tablet e deixe os dois na mesma rede."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Abrir o MultiDisplay"
!define MUI_FINISHPAGE_RUN_FUNCTION abrir
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "PortugueseBR"

; Roda sem abrir janela e devolve em $0 o código de saída.
!macro rodar COMANDO
  nsExec::ExecToLog '${COMANDO}'
  Pop $0
!macroend

; A janela reabriria o agente, e por isso sai antes dele. O agente é encerrado com calma, para se despedir
; dos aparelhos; o de outra conta do computador só aceita ser interrompido.
!macro fechar
  !insertmacro rodar '"$SYSDIR\taskkill.exe" /f /im multidisplay.exe'
  !insertmacro rodar '"$INSTDIR\multidisplayctl.exe" encerrar'
  !insertmacro rodar '"$SYSDIR\taskkill.exe" /f /im multidisplay-agent.exe'
!macroend

; O instalador tem privilégios que o programa não deve herdar. Quem o abre é a área de trabalho.
Function abrir
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\multidisplay.exe"'
FunctionEnd

Function .onInit
  ${IfNot} ${IsNativeAMD64}
    MessageBox MB_OK|MB_ICONSTOP "O MultiDisplay é para computadores com processador Intel ou AMD de 64 bits." /SD IDOK
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastBuild} 19041
    MessageBox MB_OK|MB_ICONSTOP "O MultiDisplay precisa do Windows 10, versão 2004, ou de um mais novo." /SD IDOK
    Abort
  ${EndIf}
FunctionEnd

Section
  SetShellVarContext all
  SetRegView 64
  ${If} ${FileExists} "$INSTDIR\desinstalar.exe"
    DetailPrint "Retirando a versão anterior…"
    ; Com "_?=", o desinstalador roda dali mesmo e o instalador consegue esperar por ele.
    ExecWait '"$INSTDIR\desinstalar.exe" /S /ATUALIZAR _?=$INSTDIR'
  ${EndIf}

  SetOutPath "$INSTDIR"
  File /r "${ARQUIVOS}/*"
  WriteUninstaller "$INSTDIR\desinstalar.exe"

  WriteRegStr HKLM "${CAMERA}" "" "MultiDisplay Camera"
  WriteRegStr HKLM "${CAMERA}\InprocServer32" "" "$INSTDIR\multidisplay-camera.dll"
  WriteRegStr HKLM "${CAMERA}\InprocServer32" "ThreadingModel" "Both"

  !insertmacro rodar '"$SYSDIR\netsh.exe" ${REGRA} add rule name="MultiDisplay" dir=in action=allow program="$INSTDIR\multidisplay-agent.exe" remoteip=localsubnet'

  CreateShortcut "$SMPROGRAMS\MultiDisplay.lnk" "$INSTDIR\multidisplay.exe"
  ${GetSize} "$INSTDIR" "/S=0K" $1 $2 $3
  WriteRegStr HKLM "${REGISTRO}" "DisplayName" "MultiDisplay"
  WriteRegStr HKLM "${REGISTRO}" "DisplayVersion" "${VERSAO}"
  WriteRegStr HKLM "${REGISTRO}" "DisplayIcon" "$INSTDIR\multidisplay.exe"
  WriteRegStr HKLM "${REGISTRO}" "Publisher" "MultiDisplay"
  WriteRegStr HKLM "${REGISTRO}" "URLInfoAbout" "https://jerthon.github.io/multidisplay/"
  WriteRegStr HKLM "${REGISTRO}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${REGISTRO}" "UninstallString" '"$INSTDIR\desinstalar.exe"'
  WriteRegStr HKLM "${REGISTRO}" "QuietUninstallString" '"$INSTDIR\desinstalar.exe" /S'
  WriteRegDWORD HKLM "${REGISTRO}" "EstimatedSize" $1
  WriteRegDWORD HKLM "${REGISTRO}" "NoModify" 1
  WriteRegDWORD HKLM "${REGISTRO}" "NoRepair" 1

  DetailPrint "Preparando a tela virtual…"
  !insertmacro rodar '"$INSTDIR\multidisplay-service.exe" --instalar'
  ${If} $0 == 2
    MessageBox MB_OK|MB_ICONEXCLAMATION "O driver da tela não foi instalado. Sem ele, o aparelho não vira uma segunda tela.$\r$\n$\r$\nPara tentar de novo, rode este instalador e escolha Instalar quando o Windows perguntar." /SD IDOK
    SetErrorLevel 2
  ${ElseIf} $0 != 0
    MessageBox MB_OK|MB_ICONSTOP "O serviço que cria a tela não pôde ser instalado." /SD IDOK
    SetErrorLevel 3
  ${EndIf}
SectionEnd

Section Uninstall
  SetShellVarContext all
  SetRegView 64
  ; A pasta inteira vai embora, e por isso ela precisa ser mesmo a do MultiDisplay.
  ${IfNot} ${FileExists} "$INSTDIR\multidisplay-service.exe"
    SetErrorLevel 3
    Quit
  ${EndIf}
  !insertmacro fechar
  !insertmacro rodar '"$INSTDIR\multidisplay-service.exe" --remover'
  ${GetParameters} $1
  ClearErrors
  ${GetOptions} $1 "/ATUALIZAR" $2
  ${If} ${Errors}
    !insertmacro rodar '"$INSTDIR\multidisplay-service.exe" --remover-driver'
  ${EndIf}

  !insertmacro rodar '"$SYSDIR\netsh.exe" ${REGRA} delete rule name="MultiDisplay" program="$INSTDIR\multidisplay-agent.exe"'
  DeleteRegKey HKLM "${CAMERA}"
  DeleteRegKey HKLM "${REGISTRO}"
  Delete "$SMPROGRAMS\MultiDisplay.lnk"

  ; O Windows pode ainda estar com a câmera aberta. Um arquivo em uso não pode ser apagado, mas aceita mudar
  ; de nome, e com isso uma versão nova ocupa o lugar dele sem ser levada junto na próxima partida.
  GetTempFileName $3 "$PROGRAMFILES64"
  Delete $3
  Rename "$INSTDIR\multidisplay-camera.dll" $3
  Delete /REBOOTOK $3
  RMDir /r "$INSTDIR"
SectionEnd
