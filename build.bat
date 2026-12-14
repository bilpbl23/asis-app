@echo off
chcp 65001 >nul
echo === Compile ASIS ===
where gcc >nul 2>nul
if errorlevel 1 (
  echo gcc tidak ditemukan. Install MinGW-w64 / MSYS2 / Dev-C++, atau lihat README.md
  pause
  exit /b 1
)
gcc main.c -o asis.exe -lws2_32 -Wall
if errorlevel 1 (
  echo Compile GAGAL. Cek pesan error di atas.
  pause
  exit /b 1
)
echo Berhasil. Menjalankan server...
start "" cmd /c "timeout /t 2 >nul & start http://localhost:8080"
asis.exe
pause
