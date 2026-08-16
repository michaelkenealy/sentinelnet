@echo off
cd /d "%~dp0.."
echo ===================================
echo   SentinelNet (CatHunter Turret) YOLO + Controls
echo ===================================
echo.

where python >nul 2>nul
if %errorlevel% neq 0 (
    echo ERROR: Python not found. Install Python 3.8+ and add to PATH.
    pause
    exit /b 1
)

REM Skip dependency install if already installed (saves 3-5 seconds)
python -c "import ultralytics, cv2, requests" 2>nul || (
    echo Installing dependencies...
    pip install -q -r "yolo\requirements.txt" >nul 2>nul
)

set IP=cathunter-cam.local
if not "%~1"=="" set IP=%~1

echo.
echo Checking camera board at %IP%...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ip='%IP%';" ^
  "$isIp=[System.Net.IPAddress]::TryParse($ip, [ref]([System.Net.IPAddress]::None));" ^
  "if ($isIp) { Write-Host ('Target:   direct IP ' + $ip) } else { try { $addr=[System.Net.Dns]::GetHostAddresses($ip) | Select-Object -First 1; Write-Host ('DNS:      {0} -> {1}' -f $ip,$addr.IPAddressToString) } catch { Write-Host ('DNS:      FAILED - ' + $_.Exception.Message); Write-Host 'Hint:     Try running CatHunter.bat with the camera IP, e.g. CatHunter.bat 192.168.20.100'; exit 2 } };" ^
  "try { $status=Invoke-WebRequest -UseBasicParsing -Uri ('http://'+$ip+'/status') -TimeoutSec 5; Write-Host ('Status:   ' + $status.Content) } catch { Write-Host ('Status:   FAILED - ' + $_.Exception.Message) };" ^
  "$stream=Test-NetConnection $ip -Port 81 -WarningAction SilentlyContinue;" ^
  "Write-Host ('Stream:   port 81 ' + $(if ($stream.TcpTestSucceeded) {'OPEN'} else {'CLOSED'}));" ^
  "if (-not $stream.TcpTestSucceeded) { Write-Host 'Hint:     If /status says camera:false, reseat camera ribbon or reflash camera firmware.'; exit 3 }"
if %errorlevel% neq 0 (
    echo.
    echo Camera preflight failed. Fix the board/stream first, then run this again.
    pause
    exit /b 1
)

python "yolo\stream_probe.py" "http://%IP%:81/"
if %errorlevel% neq 0 (
    echo.
    echo Camera stream opened but did not produce a JPEG frame.
    echo Power-cycle the camera board and make sure no browser or old YOLO window is already using the stream.
    pause
    exit /b 1
)

echo.
echo Starting YOLO detector on %IP%...
echo Controls: arrows=aim  space=fire  x=stop  s=sweep  click=aim  q=quit
echo.

REM Telegram alerts are optional — set TG_TOKEN and TG_CHAT as environment
REM variables before running this script to enable them.
set TG_ARGS=
if defined TG_TOKEN if defined TG_CHAT set TG_ARGS=--tg-token "%TG_TOKEN%" --tg-chat "%TG_CHAT%"

python "yolo\detect.py" --ip %IP% --model "yolo\yolov8n.pt" %TG_ARGS%

pause
