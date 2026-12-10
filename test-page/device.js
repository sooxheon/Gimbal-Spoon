// Same API for localhost (Python proxy) and the ESP32-hosted page.
// Returned settings/state are confirmed responses from the board.
// Copy this file into another web design to reuse the device connection.

function timeoutSignal(ms) {
  // AbortSignal.timeout is missing on older phones (e.g. iOS Safari < 16).
  if (typeof AbortSignal !== 'undefined' && typeof AbortSignal.timeout === 'function') {
    return AbortSignal.timeout(ms);
  }
  const controller = new AbortController();
  setTimeout(() => controller.abort(), ms);
  return controller.signal;
}

export async function deviceRequest(path, data, signal) {
  const options = data === undefined ? {} : {
    method: 'POST', body: new URLSearchParams(data)
  };
  let response;
  try {
    response = await fetch(path, {
      ...options, cache: 'no-store', signal: signal || timeoutSignal(2200)
    });
  } catch (e) {
    throw new Error('보드 응답 없음: Team1_GimbalSpoon Wi-Fi 연결과 보드 전원을 확인하세요.');
  }
  if (!response.ok) throw new Error(await response.text());
  return response;
}

export async function setSensitivity(thresholdDeg) {
  const value = Number(thresholdDeg);
  if (!Number.isFinite(value) || value < 0.2 || value > 3) {
    throw new Error('반응 임계값은 0.2~3.0° 범위입니다.');
  }
  return (await deviceRequest('/api/settings', {threshold: value.toFixed(1)})).json();
}
// Spoon degrees per 100 us of servo pulse (4.0-20.0). Tune by watching the spoon.
export async function setServoScale(degPer100us) {
  const value = Number(degPer100us);
  if (!Number.isFinite(value) || value < 4 || value > 20) {
    throw new Error('서보 각도 계수는 4.0~20.0°/100μs 범위입니다.');
  }
  return (await deviceRequest('/api/settings', {scale: value.toFixed(1)})).json();
}
// Saves the applied threshold and servo scale (only while output is off).
export async function saveSensitivity() {
  return (await deviceRequest('/api/save', {})).json();
}
export async function readState() {
  return (await deviceRequest('/api/state')).json();
}
// Keep-alive. Call every ~0.5 s while any output mode runs (board stops after 2.5 s without it).
export async function ping() {
  return (await deviceRequest('/api/ping', {})).json();
}
// swap: servo 1 = pitch; sign: +1/-1; outer: servo (1 or 2) fixed directly to the handle.
export async function setMechanics(swap, sign1, sign2, outer) {
  return (await deviceRequest('/api/mechanics', {
    swap: swap ? '1' : '0', sign1: String(sign1), sign2: String(sign2), outer: String(outer)
  })).json();
}
export async function calibrate() {
  return (await deviceRequest('/api/calibrate', {})).json();
}
export async function startServoTest(mode) {   // 1: servo 1, 2: servo 2, 3: both center
  return (await deviceRequest('/api/mode', {mode: String(mode)})).json();
}
export async function startControl() {
  return (await deviceRequest('/api/mode', {mode: '4', confirmed: '1'})).json();
}
export async function stopDevice() {
  return (await deviceRequest('/api/stop', {})).json();
}
