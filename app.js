/* ============================================================
   PEEKSMITH 3 CLONE — CONTROLADOR WEB
   Protocolo BLE: 0xFFE0 / 0xFFE1
   ============================================================ */

// ============================================================
// CONSTANTES BLE
// ============================================================
const BLE_SERVICE    = '0000ffe0-0000-1000-8000-00805f9b34fb';
const BLE_CHAR_FFE1  = '0000ffe1-0000-1000-8000-00805f9b34fb';
const BLE_CHAR_FFE2  = '0000ffe2-0000-1000-8000-00805f9b34fb';
const BLE_CHAR_FFE3  = '0000ffe3-0000-1000-8000-00805f9b34fb';
const BLE_CHAR_FFFF  = '0000ffff-0000-1000-8000-00805f9b34fb';

// ============================================================
// ESTADO GLOBAL
// ============================================================
let bleDevice    = null;
let bleServer    = null;
let charFFE1     = null;
let connected    = false;
let history      = JSON.parse(localStorage.getItem('ps3_history') || '[]');
let quickBtns    = JSON.parse(localStorage.getItem('ps3_quick')   || '[]');

// ============================================================
// INIT
// ============================================================
window.addEventListener('load', () => {
  renderHistory();
  renderCustomQuick();
  setupInput();
});

function setupInput() {
  const input = document.getElementById('msgInput');
  const count = document.getElementById('charCount');
  input.addEventListener('input', () => {
    count.textContent = `${input.value.length}/60`;
  });
}

// ============================================================
// CONEXION BLE
// ============================================================
async function connectDevice() {
  const btn = document.getElementById('connectBtn');

  if (connected) {
    disconnectDevice();
    return;
  }

  try {
    btn.textContent   = '⏳ Buscando...';
    btn.disabled      = true;

    bleDevice = await navigator.bluetooth.requestDevice({
      filters: [{ namePrefix: 'PEEKSMITH' }],
      optionalServices: [BLE_SERVICE]
    });

    bleDevice.addEventListener('gattserverdisconnected', onDisconnected);

    debugLog(`Dispositivo: ${bleDevice.name}`);
    btn.textContent = '⏳ Conectando...';

    bleServer = await bleDevice.gatt.connect();
    const service = await bleServer.getPrimaryService(BLE_SERVICE);

    // Obtener caracteristica principal
    charFFE1 = await service.getCharacteristic(BLE_CHAR_FFE1);

    // Activar notificaciones para recibir datos del dispositivo
    await charFFE1.startNotifications();
    charFFE1.addEventListener('characteristicvaluechanged', onDeviceNotify);

    onConnected(bleDevice.name);
  } catch (e) {
    debugLog(`Error: ${e.message}`);
    btn.textContent  = '📶 Conectar Dispositivo';
    btn.disabled     = false;
  }
}

function disconnectDevice() {
  if (bleDevice && bleDevice.gatt.connected) {
    bleDevice.gatt.disconnect();
  }
}

function onConnected(name) {
  connected = true;
  document.getElementById('connectBtn').textContent  = '🔗 Desconectar';
  document.getElementById('connectBtn').disabled     = false;
  document.getElementById('connectBtn').classList.add('connected');
  document.getElementById('statusLabel').textContent = name || 'CONECTADO';
  document.querySelector('.dot').className           = 'dot connected';
  document.getElementById('sendBtn').disabled        = false;
  document.getElementById('deviceName').innerHTML    = `Conectado: <strong>${name}</strong>`;
  showPreviewConnected();
  debugLog(`✅ Conectado a ${name}`);
}

function onDisconnected() {
  connected = false;
  charFFE1  = null;
  document.getElementById('connectBtn').textContent  = '📶 Conectar Dispositivo';
  document.getElementById('connectBtn').disabled     = false;
  document.getElementById('connectBtn').classList.remove('connected');
  document.getElementById('statusLabel').textContent = 'DESCONECTADO';
  document.querySelector('.dot').className           = 'dot disconnected';
  document.getElementById('sendBtn').disabled        = true;
  document.getElementById('deviceName').innerHTML    = 'Buscando: <strong>PEEKSMITH-XXXXXX</strong>';
  showPreviewIdle();
  debugLog('❌ Desconectado');
}

function onDeviceNotify(event) {
  const data = new Uint8Array(event.target.value.buffer);
  const text = new TextDecoder().decode(data);
  debugLog(`[NOTIFY] Dispositivo envió: ${text}`);
}

// ============================================================
// ENVIAR MENSAJE
// ============================================================
async function sendMessage() {
  const input = document.getElementById('msgInput');
  const msg   = input.value.trim();
  if (!msg || !connected || !charFFE1) return;

  try {
    const encoder = new TextEncoder();
    const data    = encoder.encode(msg);
    await charFFE1.writeValueWithoutResponse(data);
    debugLog(`📤 Enviado: "${msg}"`);
    addToHistory(msg);
    showPreviewMessage(msg);
    input.value = '';
    document.getElementById('charCount').textContent = '0/60';
  } catch (e) {
    debugLog(`❌ Error al enviar: ${e.message}`);
  }
}

async function quickSend(text) {
  const input = document.getElementById('msgInput');
  input.value = text;
  document.getElementById('charCount').textContent = `${text.length}/60`;
  await sendMessage();
}

async function clearDevice() {
  if (!connected || !charFFE1) return;
  try {
    const encoder = new TextEncoder();
    await charFFE1.writeValueWithoutResponse(encoder.encode(''));
    showPreviewConnected();
    debugLog('🗑️ Pantalla limpiada');
  } catch (e) {
    debugLog(`Error al limpiar: ${e.message}`);
  }
}

// ============================================================
// HISTORIAL
// ============================================================
function addToHistory(msg) {
  history.unshift({ text: msg, time: new Date().toLocaleTimeString() });
  if (history.length > 20) history.pop();
  localStorage.setItem('ps3_history', JSON.stringify(history));
  renderHistory();
}

function renderHistory() {
  const list = document.getElementById('historyList');
  if (history.length === 0) {
    list.innerHTML = '<p class="history-empty">Sin mensajes enviados</p>';
    return;
  }
  list.innerHTML = history.map((h, i) => `
    <div class="history-item" onclick="quickSend('${h.text.replace(/'/g, "\\'")}')">
      <span class="history-text">${h.text}</span>
      <span class="history-time">${h.time}</span>
    </div>
  `).join('');
}

// ============================================================
// ACCESOS RAPIDOS PERSONALIZADOS
// ============================================================
function addQuickBtn() {
  const input = document.getElementById('newQuickText');
  const text  = input.value.trim();
  if (!text) return;
  quickBtns.push(text);
  localStorage.setItem('ps3_quick', JSON.stringify(quickBtns));
  input.value = '';
  renderCustomQuick();
}

function renderCustomQuick() {
  const grid = document.getElementById('quickGrid');
  // Eliminar botones personalizados previos
  grid.querySelectorAll('.quick-btn-custom').forEach(b => b.remove());
  quickBtns.forEach((t, i) => {
    const btn = document.createElement('button');
    btn.className   = 'quick-btn quick-btn-custom';
    btn.textContent = t;
    btn.onclick     = () => quickSend(t);
    // Boton de borrar
    btn.oncontextmenu = (e) => {
      e.preventDefault();
      quickBtns.splice(i, 1);
      localStorage.setItem('ps3_quick', JSON.stringify(quickBtns));
      renderCustomQuick();
    };
    grid.appendChild(btn);
  });
}

// ============================================================
// VISTA PREVIA (Pantalla T-QT simulada)
// ============================================================
function showPreviewIdle() {
  document.getElementById('previewIdle').classList.remove('hidden');
  document.getElementById('previewMsg').classList.add('hidden');
}

function showPreviewConnected() {
  document.getElementById('previewIdle').classList.add('hidden');
  const msg = document.getElementById('previewMsg');
  msg.classList.remove('hidden');
  msg.innerHTML = '<div class="preview-ready">Listo...</div>';
}

function showPreviewMessage(text) {
  document.getElementById('previewIdle').classList.add('hidden');
  const msg = document.getElementById('previewMsg');
  msg.classList.remove('hidden');
  // Auto-escalar fuente según longitud
  const len  = text.length;
  const size = len <= 4 ? '2.5rem' : len <= 8 ? '2rem' : len <= 14 ? '1.4rem' : '1rem';
  msg.innerHTML = `<div class="preview-text" style="font-size:${size}">${text}</div>`;
}

// ============================================================
// DEBUG
// ============================================================
function debugLog(msg) {
  console.log(msg);
  const log  = document.getElementById('debugLog');
  const line = document.createElement('div');
  line.className   = 'debug-line';
  line.textContent = `[${new Date().toLocaleTimeString()}] ${msg}`;
  log.prepend(line);
  while (log.children.length > 30) log.removeChild(log.lastChild);
}

function toggleDebug() {
  document.getElementById('debugLog').classList.toggle('hidden');
}
