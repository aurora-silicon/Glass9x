#include <windows.h>
void WINAPI WinMainCRTStartup(void) {
  MSG m;
  WritePrivateProfileStringA("boot","shell","Explorer.exe","system.ini");
  PeekMessageA(&m,NULL,0,0,PM_NOREMOVE);
  WinExec("C:\\WINDOWS\\EXPLORER.EXE",SW_SHOWNORMAL);
  for (int n=0;n<100&&!FindWindowA("Shell_TrayWnd",NULL);n++) Sleep(250);
  Sleep(3200);
  WinExec("C:\\WINDOWS\\SYSTEM\\SYSTRAY.EXE 1",SW_SHOWNORMAL);
  Sleep(2200);
  WinExec("C:\\G9X\\G9XAPM.EXE",SW_SHOWNORMAL);
  Sleep(3300);
  WinExec("C:\\G9X\\G9XSCRL.EXE",SW_SHOWNORMAL);
  WinExec("C:\\G9X\\G9XSMC.EXE",SW_SHOWNORMAL);
  Sleep(3000);
  WinExec("C:\\WINDOWS\\SYSTEM\\SYSTRAY.EXE 1",SW_SHOWNORMAL);
  Sleep(1400);
  WinExec("C:\\G9X\\G9FIRST.EXE",SW_SHOWNORMAL);
  ExitProcess(0);
}
