let ws;
let reconnectTimer = null;
let isRestarting = false;

const consoleEl = document.getElementById('console');
const wsBadge = document.getElementById('ws-status');
const modeBadge = document.getElementById('mode-badge');
const bleBadge = document.getElementById('ble-status');
const btBadge = document.getElementById('bt-status');
const bleDisconnectBtn = document.getElementById('ble-disconnect-btn');
const btDisconnectBtn = document.getElementById('bt-disconnect-btn');
const input = document.getElementById('msg-input');
const targetSelect = document.getElementById('target-select');
const modeBleBtns = document.querySelectorAll('.mode-btn');

let bleDevice = null;
let btDevice = null;
let currentMode = 'ble';

function connect() {
    ws = new WebSocket(`ws://${location.hostname}:81`);

    ws.onopen = () => {
        clearTimeout(reconnectTimer);
        setBadge(wsBadge, true, 'WebSocket');
        if (isRestarting) {
            log('sys', 'Перепідключено після перезавантаження');
            isRestarting = false;
        } else {
            log('sys', 'WebSocket підключено');
        }
    };

    ws.onclose = () => {
        setBadge(wsBadge, false, 'WebSocket');
        if (isRestarting) {
            log('sys', 'ESP32 перезавантажується, чекаємо...');
        } else {
            log('err', 'WebSocket відключено, перепідключаємось...');
        }
        reconnectTimer = setTimeout(connect, 2000);
    };

    ws.onmessage = (event) => {
        try {
            const msg = JSON.parse(event.data);

            if (msg.type === 'sys_status') {
                currentMode = msg.mode;
                updateModeUI(msg.mode);
                modeBadge.textContent = msg.mode.toUpperCase();

                if (msg.ble_connected) {
                    bleDevice = msg.ble_device;
                    setBadge(bleBadge, true, `BLE: ${bleDevice}`);
                    bleDisconnectBtn.style.display = 'inline-block';
                } else {
                    bleDevice = null;
                    setBadge(bleBadge, false, 'BLE');
                    bleDisconnectBtn.style.display = 'none';
                }

                if (msg.bt_connected) {
                    btDevice = msg.bt_device;
                    setBadge(btBadge, true, `BT: ${btDevice}`);
                    btDisconnectBtn.style.display = 'inline-block';
                } else {
                    btDevice = null;
                    setBadge(btBadge, false, 'BT');
                    btDisconnectBtn.style.display = 'none';
                }

            } else if (msg.type === 'ble_rx') {
                log('rx', `[BLE ← ${bleDevice || '?'}] ${msg.data}`);

            } else if (msg.type === 'bt_rx') {
                log('rx', `[BT ← ${btDevice || '?'}] ${msg.data}`);

            } else if (msg.type === 'ble_status') {
                if (msg.connected) {
                    bleDevice = msg.device;
                    setBadge(bleBadge, true, `BLE: ${bleDevice}`);
                    bleDisconnectBtn.style.display = 'inline-block';
                    log('sys', `BLE підключено: ${bleDevice}`);
                } else {
                    bleDevice = null;
                    setBadge(bleBadge, false, 'BLE');
                    bleDisconnectBtn.style.display = 'none';
                    log('sys', 'BLE відключено');
                }

            } else if (msg.type === 'bt_status') {
                if (msg.connected) {
                    btDevice = msg.device;
                    setBadge(btBadge, true, `BT: ${btDevice}`);
                    btDisconnectBtn.style.display = 'inline-block';
                    log('sys', `BT підключено: ${btDevice}`);
                } else {
                    btDevice = null;
                    setBadge(btBadge, false, 'BT');
                    btDisconnectBtn.style.display = 'none';
                    log('sys', 'BT відключено');
                }

            } else if (msg.type === 'restarting') {
                isRestarting = true;
                log('sys', `Перемикаємось на режим ${msg.mode.toUpperCase()}, перезавантаження...`);
            }

        } catch {
            log('rx', event.data);
        }
    };
}

function setMode(mode) {
    if (mode === currentMode) return;
    if (ws.readyState !== WebSocket.OPEN) return;
    ws.send(JSON.stringify({ type: 'set_mode', mode }));
}

function updateModeUI(mode) {
    modeBleBtns.forEach(btn => {
        btn.classList.toggle('active', btn.dataset.mode === mode);
    });
    // Показуємо тільки потрібні елементи
    document.getElementById('ble-row').style.display = mode === 'ble' ? 'flex' : 'none';
    document.getElementById('bt-row').style.display = mode === 'bt' ? 'flex' : 'none';
    targetSelect.innerHTML = mode === 'ble'
        ? '<option value="ble">→ BLE</option>'
        : '<option value="bt">→ BT</option>';
}

function sendMessage() {
    const text = input.value.trim();
    if (!text || ws.readyState !== WebSocket.OPEN) return;

    if (currentMode === 'ble' && bleDevice) {
        ws.send(JSON.stringify({ type: 'ble_tx', data: text }));
        log('tx', `[BLE → ${bleDevice}] ${text}`);
    } else if (currentMode === 'bt' && btDevice) {
        ws.send(JSON.stringify({ type: 'bt_tx', data: text }));
        log('tx', `[BT → ${btDevice}] ${text}`);
    } else {
        log('err', 'Пристрій не підключено');
        return;
    }
    input.value = '';
}

function disconnectBle() {
    ws.send(JSON.stringify({ type: 'ble_disconnect' }));
    log('sys', 'Запит на відключення BLE...');
}

function disconnectBt() {
    ws.send(JSON.stringify({ type: 'bt_disconnect' }));
    log('sys', 'Запит на відключення BT...');
}

input.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') sendMessage();
});

function log(type, text) {
    const line = document.createElement('div');
    line.className = `log-line ${type}`;
    const time = new Date().toLocaleTimeString('uk-UA', { hour12: false });
    line.innerHTML = `<span class="time">${time}</span><span class="text">${escapeHtml(text)}</span>`;
    consoleEl.appendChild(line);
    consoleEl.scrollTop = consoleEl.scrollHeight;
}

function escapeHtml(str) {
    return String(str)
        .replace(/&/g, '&amp;')
        .replace(/</g, '&lt;')
        .replace(/>/g, '&gt;');
}

function setBadge(el, connected, label) {
    el.className = `badge ${connected ? 'connected' : 'disconnected'}`;
    el.textContent = label;
}

function clearConsole() {
    consoleEl.innerHTML = '';
}

connect();