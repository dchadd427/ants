'use strict';

const fs = require('fs');
const path = require('path');
const { execFile } = require('child_process');

// Constant, zero-input Win32 keybd_event script using in-memory .NET Reflection.Emit
// (zero csc.exe invocation, zero temporary files on disk). Always releases 'H' (0x48)
// and VK_LWIN (0x5B, extended key) inside a native finally block so Win can never stick.
const WIN32_VOICE_TYPING_PS_SCRIPT = [
  "$ErrorActionPreference = 'Stop'",
  "$asm = [AppDomain]::CurrentDomain.DefineDynamicAssembly((New-Object Reflection.AssemblyName('AntsWinVoiceKey')), [Reflection.Emit.AssemblyBuilderAccess]::Run)",
  "$mod = $asm.DefineDynamicModule('AntsWinVoiceKeyMod')",
  "$tb = $mod.DefineType('AntsWinVoiceNative', [Reflection.TypeAttributes]::Public)",
  "$flags = [Reflection.MethodAttributes]::Public -bor [Reflection.MethodAttributes]::Static -bor [Reflection.MethodAttributes]::PinvokeImpl",
  "$cc = [Runtime.InteropServices.CallingConvention]::Winapi",
  "$cs = [Runtime.InteropServices.CharSet]::Auto",
  "$kb = $tb.DefinePInvokeMethod('keybd_event', 'user32.dll', $flags, [Reflection.CallingConventions]::Standard, [void], [Type[]]@([byte],[byte],[uint32],[UIntPtr]), $cc, $cs)",
  "$kb.SetImplementationFlags([Reflection.MethodImplAttributes]::PreserveSig)",
  "$mv = $tb.DefinePInvokeMethod('MapVirtualKey', 'user32.dll', $flags, [Reflection.CallingConventions]::Standard, [uint32], [Type[]]@([uint32],[uint32]), $cc, $cs)",
  "$mv.SetImplementationFlags([Reflection.MethodImplAttributes]::PreserveSig)",
  "$ga = $tb.DefinePInvokeMethod('GetAsyncKeyState', 'user32.dll', $flags, [Reflection.CallingConventions]::Standard, [int16], [Type[]]@([int32]), $cc, $cs)",
  "$ga.SetImplementationFlags([Reflection.MethodImplAttributes]::PreserveSig)",
  "$t = $tb.CreateType()",
  "$scWin = [byte]($t::MapVirtualKey(0x5B, 0) -band 0xFF)",
  "$scH = [byte]($t::MapVirtualKey(0x48, 0) -band 0xFF)",
  "try {",
  "  $t::keybd_event(0x5B, $scWin, 0x0001, [UIntPtr]::Zero)",
  "  Start-Sleep -Milliseconds 20",
  "  $t::keybd_event(0x48, $scH, 0x0000, [UIntPtr]::Zero)",
  "  Start-Sleep -Milliseconds 20",
  "} finally {",
  "  $t::keybd_event(0x48, $scH, 0x0002, [UIntPtr]::Zero)",
  "  Start-Sleep -Milliseconds 10",
  "  $t::keybd_event(0x5B, $scWin, 0x0003, [UIntPtr]::Zero)",
  "  if (($t::GetAsyncKeyState(0x5B) -band 0x8000) -ne 0) {",
  "    $t::keybd_event(0x5B, $scWin, 0x0003, [UIntPtr]::Zero)",
  "  }",
  "}",
  "Write-Output 'ANTS_VOICE_OK'",
].join('; ');

function resolveWindowsPowerShellPath(env, existsSyncFn) {
  const envObj = env && typeof env === 'object' ? env : process.env;
  const checkExists = typeof existsSyncFn === 'function' ? existsSyncFn : fs.existsSync;
  const sysRoot = typeof envObj.SystemRoot === 'string' && envObj.SystemRoot.trim()
    ? envObj.SystemRoot.trim()
    : 'C:\\Windows';
  const candidate = path.win32.join(sysRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe');
  try {
    if (checkExists(candidate)) return candidate;
  } catch (_err) {}
  return 'powershell.exe';
}

function focusTargetWindow(win) {
  if (!win) return false;
  if (typeof win.isDestroyed === 'function' && win.isDestroyed()) return false;
  try {
    if (typeof win.isMinimized === 'function' && win.isMinimized() && typeof win.restore === 'function') {
      win.restore();
    }
  } catch (_err) {}
  try {
    if (typeof win.focus === 'function') win.focus();
  } catch (_err) {}
  try {
    if (win.webContents && typeof win.webContents.focus === 'function') {
      win.webContents.focus();
    }
  } catch (_err) {}
  return true;
}

function createVoiceDictationStarter(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const platform = typeof opts.platform === 'string' && opts.platform ? opts.platform : process.platform;
  const getMainWindow = typeof opts.getMainWindow === 'function' ? opts.getMainWindow : () => null;
  const menu = opts.menu || null;
  const execFileFn = typeof opts.execFileFn === 'function' ? opts.execFileFn : execFile;
  const timeoutMs = typeof opts.timeoutMs === 'number' && opts.timeoutMs > 0 ? opts.timeoutMs : 8000;
  const env = opts.env && typeof opts.env === 'object' ? opts.env : process.env;
  const existsSyncFn = typeof opts.existsSyncFn === 'function' ? opts.existsSyncFn : undefined;

  let inFlight = null;

  return function startVoiceDictation() {
    if (inFlight) return inFlight;

    const win = getMainWindow();
    if (!focusTargetWindow(win)) {
      return Promise.resolve({ ok: false, platform, error: 'no-window' });
    }

    if (platform === 'win32') {
      const psExe = resolveWindowsPowerShellPath(env, existsSyncFn);
      const args = ['-NoLogo', '-NoProfile', '-NonInteractive', '-InputFormat', 'None', '-Command', WIN32_VOICE_TYPING_PS_SCRIPT];
      inFlight = new Promise((resolve) => {
        try {
          const child = execFileFn(
            psExe,
            args,
            {
              shell: false,
              windowsHide: true,
              timeout: timeoutMs,
              maxBuffer: 64 * 1024,
            },
            (err, stdout) => {
              focusTargetWindow(getMainWindow());
              if (!err && String(stdout || '').includes('ANTS_VOICE_OK')) {
                resolve({ ok: true, platform: 'win32', method: 'win-h' });
                return;
              }
              resolve({ ok: false, platform: 'win32', error: 'trigger-failed' });
            }
          );
          if (child && child.stdin && typeof child.stdin.end === 'function') {
            try { child.stdin.end(); } catch (_stdinErr) {}
          }
        } catch (_err) {
          resolve({ ok: false, platform: 'win32', error: 'trigger-failed' });
        }
      }).finally(() => {
        inFlight = null;
      });
      return inFlight;
    }

    if (platform === 'darwin') {
      if (menu && typeof menu.sendActionToFirstResponder === 'function') {
        try {
          menu.sendActionToFirstResponder('startDictation:');
          return Promise.resolve({ ok: true, platform: 'darwin', method: 'first-responder' });
        } catch (_err) {
          return Promise.resolve({ ok: false, platform: 'darwin', error: 'trigger-failed' });
        }
      }
      return Promise.resolve({ ok: false, platform: 'darwin', unsupported: true });
    }

    return Promise.resolve({ ok: false, platform, unsupported: true });
  };
}

module.exports = {
  WIN32_VOICE_TYPING_PS_SCRIPT,
  resolveWindowsPowerShellPath,
  focusTargetWindow,
  createVoiceDictationStarter,
};
