import { deviceRequest as request } from './device.js';

const $ = id => document.getElementById(id);
let busy = false, initialized = false, mechanicsDirty = true;
const samples = [];

function notice(text) { $('notice').textContent = text; }

async function action(path, data = {}, okText = '') {
  if (busy) return false;
  busy = true;
  notice('');
  try {
    const r = await request(path, data);
    show(await r.json());
    if (okText) notice(okText);
    return true;
  } catch (e) {
    notice(e.message);
    return false;
  } finally {
    busy = false;
  }
}

$('threshold').oninput = () => {
  $('thresholdValue').textContent = (+$('threshold').value).toFixed(1) + '°';
};
$('scale').oninput = () => {
  $('scaleValue').textContent = (+$('scale').value).toFixed(1) + '°';
};

// Stop is never blocked by "busy".
$('stop').onclick = async () => {
  try { show(await (await request('/api/stop', {})).json()); notice('신호 중지 요청 완료'); }
  catch (e) { notice('중지 요청 실패: 필요하면 전원을 분리하세요.'); }
};

document.querySelectorAll('[data-mode]').forEach(b => {
  b.onclick = () => action('/api/mode', {mode: b.dataset.mode});
});

// After 2 s the board reports the result; show it in the notice too.
$('calibrate').onclick = async () => {
  const ok = await action('/api/calibrate', {}, '영점 설정 중: 스푼이 수평으로 보이게 손잡이를 잡고 약 2초간 움직이지 마세요.');
  if (!ok) return;
  for (let i = 0; i < 25; i++) {
    await new Promise(r => setTimeout(r, 300));
    try {
      const s = await (await request('/api/ping', {})).json();
      if (!s.calibrating) { show(s); notice(s.status); return; }
    } catch (e) { /* keep waiting */ }
  }
  notice('영점 결과를 받지 못했습니다. 1번 칸 상태 줄을 확인하세요.');
};

$('mechanics').onclick = async () => {
  $('confirmed').checked = false;
  mechanicsDirty = true;
  const ok = await action('/api/mechanics',
    {sign1: $('sign1').value, sign2: $('sign2').value, swap: $('swap').value, outer: $('outer').value});
  if (ok) { mechanicsDirty = false; notice('축·방향이 보드에 적용되었습니다.'); }
};
['sign1', 'sign2', 'swap', 'outer'].forEach(id => {
  $(id).onchange = () => { $('confirmed').checked = false; mechanicsDirty = true; };
});

$('apply').onclick = () => action('/api/settings',
  {threshold: $('threshold').value, scale: $('scale').value}, '임계값과 서보 계수가 적용되었습니다.');
$('save').onclick = () => action('/api/save', {}, '');
$('autoOn').onclick = () => action('/api/settings', {autoLevel: '1'}, '자동 수평 보정을 켰습니다. 이 페이지를 닫으면 작동합니다.');
$('autoOff').onclick = () => action('/api/settings', {autoLevel: '0'}, '자동 수평 보정을 껐습니다.');
document.querySelectorAll('[data-threshold]').forEach(b => {
  b.onclick = () => {
    $('threshold').value = b.dataset.threshold;
    $('threshold').oninput();
    action('/api/settings', {threshold: b.dataset.threshold}, '임계값이 적용되었습니다.');
  };
});

$('control').onclick = () => {
  if (mechanicsDirty) { notice('축·방향 적용 버튼을 먼저 눌러주세요.'); return; }
  if (!$('confirmed').checked) { notice('먼저 센서와 축·방향을 확인하고 체크하세요.'); return; }
  action('/api/mode', {mode: '4', confirmed: '1'});
};

function show(s) {
  $('status').textContent = (s.imu ? '센서 연결됨 · ' : `센서 연결 실패 (${s.imuError || '원인 확인 중'}) · `) + s.status;
  const d = v => (v >= 0 ? '+' : '') + v.toFixed(1) + '°';
  $('roll').textContent = s.roll.toFixed(1) + '°' + (s.calibrated ? ` (영점 대비 ${d(s.dRoll)})` : '');
  $('pitch').textContent = s.pitch.toFixed(1) + '°' + (s.calibrated ? ` (영점 대비 ${d(s.dPitch)})` : '');
  const cal = s.calibrating ? '진행 중' : (s.calibrated ? '완료' : '필요');
  const out = s.mode === 0 ? ' (출력 꺼짐)' : '';
  $('detail').textContent =
    `적용 임계값 ${s.threshold.toFixed(1)}° (저장 ${s.savedThreshold.toFixed(1)}°) / 서보 계수 ${s.scale.toFixed(1)}°/100μs` +
    ` (저장 ${s.savedScale.toFixed(1)}) / 영점 ${cal} / 축·방향 ${s.mechanicsSet ? '적용됨' : '미적용'}` +
    ` / 주기 ${s.sampleMs.toFixed(1)}ms / 명령 펄스 ${s.p1}, ${s.p2}μs${out}`;
  if (!s.mechanicsSet) mechanicsDirty = true;   // never applied
  $('autoState').textContent = `자동 수평 보정: ${s.levelText}`;
  $('autoDetail').textContent = `사용 설정 ${s.autoLevel ? '켜짐' : '꺼짐'} / 저장된 설정 ${s.setupSaved ? '있음' : '없음 (축·방향 적용 → 영점 → 설정 저장 필요)'}` +
    ` / 떨림 ${s.tremorHz > 0 ? s.tremorHz.toFixed(1) + 'Hz' : '-'} · ${s.tremorG.toFixed(3)}g / 들고 있음 ${s.inUse ? '예' : '아니오'}`;
  if (!initialized) {
    if (s.mechanicsSet) mechanicsDirty = false; // saved axis/sign loaded from the board
    $('threshold').value = s.threshold;
    $('threshold').oninput();
    $('scale').value = s.scale;
    $('scale').oninput();
    $('swap').value = s.swap ? '1' : '0';
    $('outer').value = String(s.outer);
    $('sign1').value = String(s.sign1);
    $('sign2').value = String(s.sign2);
    initialized = true;
  }
}

function draw() {
  const c = $('chart').getContext('2d'), w = 650, h = 150;
  c.clearRect(0, 0, w, h);
  c.strokeStyle = '#ccd5e5';
  c.beginPath(); c.moveTo(0, h / 2); c.lineTo(w, h / 2); c.stroke();
  ['#4568ce', '#198873'].forEach((color, k) => {
    c.strokeStyle = color;
    c.beginPath();
    samples.forEach((v, i) => {
      const x = i * w / 99, y = h / 2 - Math.max(-30, Math.min(30, v[k])) * 2;
      i ? c.lineTo(x, y) : c.moveTo(x, y);
    });
    c.stroke();
  });
}

// One request per cycle: /api/ping keeps output alive AND returns the state.
async function poll() {
  if (!busy) {
    try {
      const s = await (await request('/api/ping', {})).json();
      show(s);
      samples.push(s.calibrated ? [s.dRoll, s.dPitch] : [s.roll, s.pitch]);
      if (samples.length > 100) samples.shift();
      draw();
    } catch (e) {
      $('status').textContent = '연결 끊김: Team1_GimbalSpoon Wi-Fi를 확인하세요.';
    }
  }
  setTimeout(poll, 400);
}
poll();
