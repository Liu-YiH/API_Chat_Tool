const { app, BrowserWindow, Menu } = require('electron');  // ← 加入 Menu
const { spawn } = require('child_process');
const path = require('path');

let backendProcess = null;

function startBackend() {
    const backendPath = path.join(
        __dirname,
        '../backend/cmake-build-debug/llm_backend.exe'
    );
    backendProcess = spawn(backendPath, [], {
        env: { ...process.env },
        stdio: ['ignore', 'pipe', 'pipe']
    });
    backendProcess.stdout.on('data', (data) => {
        console.log('[Backend]', data.toString());
    });
    backendProcess.stderr.on('data', (data) => {
        console.error('[Backend Error]', data.toString());
    });
    backendProcess.on('exit', (code) => {
        console.log('[Backend] process exited, code:', code);
    });
}

function createWindow() {
    const win = new BrowserWindow({
        width: 900,
        height: 700,
        webPreferences: {
            nodeIntegration: true,
            contextIsolation: false
        }
    });
    win.loadFile('index.html');

    // ✅ 注册标准编辑菜单，修复 Ctrl+C/V/X/A 快捷键
    const menu = Menu.buildFromTemplate([
        {
            label: '编辑',
            submenu: [
                { role: 'undo',      label: '撤销' },
                { role: 'redo',      label: '重做' },
                { type: 'separator' },
                { role: 'cut',       label: '剪切' },
                { role: 'copy',      label: '复制' },
                { role: 'paste',     label: '粘贴' },
                { role: 'selectAll', label: '全选' }
            ]
        }
    ]);
    Menu.setApplicationMenu(menu);
}

app.whenReady().then(() => {
    startBackend();
    setTimeout(createWindow, 1000);
});

app.on('will-quit', () => {
    if (backendProcess) {
        backendProcess.kill();
    }
});