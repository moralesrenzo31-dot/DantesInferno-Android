@echo off
if not exist "%~dp0..\generated\default\codegen.d" type nul > "%~dp0..\generated\default\codegen.d"
type nul > "%~dp0..\generated\default\codegen.build.stamp"
exit /b 0
