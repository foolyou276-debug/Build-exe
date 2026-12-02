@echo off
cl /EHsc /O2 /std:c++17 annoyware.cpp ^
   /link ole32.lib oleaut32.lib wbemuuid.lib ^
   /OUT:wupd.exe /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
