#include <windows.h>
void WINAPI WinMainCRTStartup(void){
 MSG m;
 STARTUPINFOA si;
 PROCESS_INFORMATION pi;
 char cmd[164];
 PeekMessageA(&m,NULL,0,0,PM_NOREMOVE);
 SetCurrentDirectoryA("C:\\RETRO");
 for(unsigned j=0;j<sizeof(si);++j)((BYTE*)&si)[j]=0;
 si.cb=sizeof(si);
 lstrcpyA(cmd, "C:\\RETRO\\RETROZILLA.EXE -nosplash -url file:///C:/RETRO/START.HTM");
 if(!CreateProcessA(NULL,cmd,NULL,NULL,FALSE,0,NULL,NULL,&si,&pi)){
   MessageBoxA(0,"Unable to start RetroZilla.","Web browser",MB_OK|MB_ICONEXCLAMATION);
   ExitProcess(1);
 }
 CloseHandle(pi.hThread);
 /* The original English first-run prompt is a Mozilla dialog without
    standard child controls. Cancel only on the exact local start page. */
 for(int i=0;i<420;++i){
   DWORD dlgpid=0,homepid=0;
   HWND dlg=FindWindowA("#32770","RetroZilla");
   HWND home=FindWindowA("MozillaUIWindowClass","Glass9x | M3 Max - RetroZilla");
   RECT r;
   if(dlg && home && GetWindowRect(dlg,&r) && r.right-r.left==551 && r.bottom-r.top==118){
     GetWindowThreadProcessId(dlg,&dlgpid);GetWindowThreadProcessId(home,&homepid);
     if(dlgpid==pi.dwProcessId && homepid==dlgpid){PostMessageA(dlg,WM_CLOSE,0,0);break;}
   }
   if(WaitForSingleObject(pi.hProcess,500)!=WAIT_TIMEOUT)break;
 }
 CloseHandle(pi.hProcess);
 ExitProcess(0);
}
