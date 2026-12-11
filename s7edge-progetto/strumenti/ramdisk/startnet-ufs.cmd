@echo off
wpeinit
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Lucida Console" /f
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 0x00400000 /f
reg add "HKCU\Console" /v ScreenBufferSize /t REG_DWORD /d 0x0028002D /f
reg add "HKCU\Console" /v WindowSize /t REG_DWORD /d 0x0028002D /f
start "S7 EDGE" cmd /k X:\Windows\System32\ufstest.cmd
