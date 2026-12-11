@echo off
rem SportDesk Link unter Windows ohne Konsolenfenster starten (Abhaengigkeiten: pip install -r requirements-win.txt)
rem Laeuft er schon, beendet sich der zweite Start sofort selbst.
cd /d "%~dp0"
where pythonw >nul 2>nul && (start "" pythonw pclink.py) || (start "" /min python pclink.py)
