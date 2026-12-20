const { execSync } = require("child_process");
const fs = require("fs");
const os = require("os");
const path = require("path");
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;

function getLiveEnvPath() {
  let combined = process.env.PATH || "";
  if (process.platform === "win32") {
    for (const key of [
      "HKCU\\Environment",
      "HKLM\\SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"
    ]) {
      try {
        const out = execSync(`reg query "${key}" /v Path`, { encoding: "utf8" });
        const match = out.match(/Path\s+REG_(?:EXPAND_)?SZ\s+(.+)/i);
        if (match && match[1]) {
          combined += path.delimiter + match[1].trim();
        }
      } catch (_) {}
    }
  }
  return combined;
}

function findInPath(exeName, envPath) {
  for (const dir of (envPath || "").split(path.delimiter)) {
    if (!dir) continue;
    const expanded = dir.replace(/%([^%]+)%/g, (_, v) => process.env[v] || "");
    const full = path.join(expanded, exeName);
    if (fs.existsSync(full)) return full;
  }
  return null;
}

function resolveServerCommand(envPath) {
  const config = vscode.workspace.getConfiguration("thorne");
  const custom = config.get("serverPath");
  if (custom && fs.existsSync(custom)) return custom;

  const isWin = process.platform === "win32";
  const exeName = isWin ? "thc.exe" : "thc";

  const installed = isWin
    ? path.join(process.env.LOCALAPPDATA || path.join(os.homedir(), "AppData", "Local"), "Thorne", "bin", "thc.exe")
    : path.join(os.homedir(), ".thorne", "bin", "thc");
  if (fs.existsSync(installed)) return installed;

  return findInPath(exeName, envPath);
}

async function activate(context) {
  const env = { ...process.env };
  env.PATH = getLiveEnvPath();
  if (process.platform === "win32") {
    env.PATH = "C:\\mingw64\\bin" + path.delimiter + env.PATH;
  }

  let command = resolveServerCommand(env.PATH);
  if (!command) {
    const choice = await vscode.window.showErrorMessage(
      "Thorne: Could not find 'thc.exe' in PATH or %LOCALAPPDATA%\\Thorne\\bin.",
      "Locate thc.exe"
    );
    if (choice === "Locate thc.exe") {
      const picked = await vscode.window.showOpenDialog({
        canSelectMany: false,
        openLabel: "Select thc executable"
      });
      if (picked && picked[0]) {
        command = picked[0].fsPath;
        try {
          await vscode.workspace.getConfiguration("thorne").update(
            "serverPath",
            command,
            vscode.ConfigurationTarget.Global
          );
        } catch (_) {}
      }
    }
    if (!command) return;
  }

  const serverOptions = {
    command,
    args: ["--lsp"],
    transport: TransportKind.stdio,
    options: { env }
  };

  const clientOptions = {
    documentSelector: [{ scheme: "file", language: "thorne" }]
  };

  client = new LanguageClient(
    "thorneLsp",
    "Thorne Language Server",
    serverOptions,
    clientOptions
  );
  client.start();
}

function deactivate() {
  return client ? client.stop() : undefined;
}

module.exports = { activate, deactivate };
