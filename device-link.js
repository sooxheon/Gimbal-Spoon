/* =========================================================
   온결 스푼 – 스푼 기기 연결 (device-link.js)
   ---------------------------------------------------------
   - index.html 에서 app.js 다음에 읽음. app.js 의 window.Spoon API 만 사용.
   - 스푼 보드가 이 페이지를 보여줄 때(http://192.168.4.1) 또는
     개발용 server.py 로 열었을 때(http://127.0.0.1:8000) 기기와 연결됨.
   - 기기가 없으면(파일로 열기, 일반 웹 호스팅 등) 아무것도 바꾸지 않음 → 기존 데모 그대로.

   하는 일
   - 0.5초마다 /api/state 를 읽어 실시간 떨림(Hz, g)과 기기 상태를 앱에 반영
   - 식사 자동 기록: 스푼을 들고 움직이면(inUse) app.js 가 측정을 시작하도록 값을 넘김
   - 민감도(높음/보통/낮음)를 보드의 반응 임계값(0.3° / 0.8° / 2.0°)으로 전달·저장
   - 수평 보정은 보드가 혼자 함. 이 파일은 보정을 켜거나 끄지 않음.
   ========================================================= */
(() => {
  'use strict';

  const Spoon = window.Spoon;
  if (!Spoon) return;

  const POLL_MS = 500;
  const OFFLINE_AFTER_FAILS = 3;
  const SENS_THRESHOLD = { high: 0.3, mid: 0.8, low: 2.0 }; // 앱 민감도 → 보드 반응 임계값(°)

  let online = false;        // 지금 보드와 연결됨
  let fails = 0;
  let userDisconnected = false; // 설정 → 기기 관리 → '연결 해제'
  let autoBlocked = false;   // 측정을 끝낸 뒤 스푼을 내려놓기 전까지는 자동 기록을 다시 시작하지 않음

  // AbortSignal.timeout 이 없는 구형 휴대폰 대비
  function timeoutSignal(ms) {
    if (typeof AbortSignal !== 'undefined' && typeof AbortSignal.timeout === 'function') return AbortSignal.timeout(ms);
    const c = new AbortController();
    setTimeout(() => c.abort(), ms);
    return c.signal;
  }

  async function request(path, data) {
    const opts = data === undefined ? {} : { method: 'POST', body: new URLSearchParams(data) };
    const res = await fetch(path, { ...opts, cache: 'no-store', signal: timeoutSignal(1500) });
    if (!res.ok) throw new Error(await res.text());
    return res.json();
  }

  function pushSensitivity(level) {
    const t = SENS_THRESHOLD[level];
    if (!t || !online) return;
    request('/api/settings', { threshold: t.toFixed(1), persist: '1' }).catch(() => {
      /* 다음 연결 때 다시 보냄 */
    });
  }

  function onState(s) {
    fails = 0;
    if (!online) {
      online = true;
      Spoon.device.realSensor = true; // app.js: 가짜 측정값 대신 기기 값 사용
      pushSensitivity(Spoon.settings.sensitivity);
    }
    Spoon.setDevice({
      connected: true,
      battery: s.battery,      // 보드에 배터리 측정 회로가 아직 없어 임시 값(펌웨어 BATTERY_PLACEHOLDER_PCT)
      firmware: s.fw,
      leveling: s.levelText,   // 수평 보정 상태: 작동 중 / 쉬는 중 / 설정 필요 ...
    });

    const hz = s.tremorHz > 0 ? s.tremorHz : NaN; // 뚜렷한 떨림이 없으면 주파수는 이전 값 유지
    if (Spoon.state === 'idle') {
      if (!s.inUse) autoBlocked = false;
      // 측정 중이 아닐 때 값을 넘기면 app.js 가 '식사 자동 기록' 설정에 따라 측정을 시작함
      if (s.inUse && Spoon.settings.autoRecord && !autoBlocked) Spoon.setLive(hz, s.tremorG);
    } else if (Spoon.state === 'running') {
      Spoon.setLive(hz, s.tremorG);
    }
  }

  function onFail() {
    fails += 1;
    if (!online || fails < OFFLINE_AFTER_FAILS) return;
    online = false;
    Spoon.device.realSensor = false;
    Spoon.setDevice({ connected: false });
  }

  async function poll() {
    if (!userDisconnected && !document.hidden) {
      try {
        onState(await request('/api/state'));
      } catch {
        onFail();
      }
    }
    setTimeout(poll, POLL_MS);
  }

  Spoon.on('end', () => {
    autoBlocked = true;
  });
  Spoon.on('setting', ({ key, value }) => {
    if (key === 'sensitivity') pushSensitivity(value);
  });
  Spoon.on('disconnect', () => {
    userDisconnected = true;
    online = false;
    Spoon.device.realSensor = false;
  });
  Spoon.on('connect', () => {
    userDisconnected = false;
  });

  poll();
})();
