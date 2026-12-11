/* =========================================================
   온결 스푼 – 스푼 기기 연결 (device-link.js)
   ---------------------------------------------------------
   - index.html 에서 app.js 다음에 읽음. app.js 의 window.Spoon API 만 사용.
   - 스푼 보드가 이 페이지를 보여줄 때(http://192.168.4.1) 또는
     개발용 server.py 로 열었을 때(http://127.0.0.1:8000) 기기와 연결됨.
   - 기기가 없으면(파일로 열기, 일반 웹 호스팅 등) 아무것도 바꾸지 않음 → 기존 데모 그대로.
   - 인터넷 주소(https, 예: GitHub Pages 둘러보기 주소)로 열었을 때는 기기에 연결을 시도하지 않음.
     스푼 보드는 http 로만 열리므로 https 페이지에서는 어차피 연결할 수 없음.

   하는 일
   - 0.5초마다 /api/state 를 읽어 실시간 떨림(Hz, g)과 기기 상태를 앱에 반영
   - 식사 자동 기록: 스푼을 들고 움직이면(inUse) app.js 가 측정을 시작하도록 값을 넘김
   - 민감도(높음/보통/낮음)를 보드의 반응 임계값(0.3° / 0.8° / 2.0°)으로 전달·저장
   - 수평 보정은 보드가 혼자 함. 이 파일은 보정을 켜거나 끄지 않음.
   - 설정 → 측정 → '식사 각도': 밥을 뜰 때의 손잡이 각도를 스푼을 기울여 기록 (보드에 저장)
   ========================================================= */
(() => {
  'use strict';

  const Spoon = window.Spoon;
  if (!Spoon) return;
  if (location.protocol === 'https:') return; // 인터넷 둘러보기 주소: 데모 화면만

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

  /* ---------- 식사 각도 ----------
     밥을 뜰 때 손잡이를 숙이는 각도를 사용자가 스푼을 직접 기울여 한 번 기록함.
     그 각도 가까이 숙이면 보드가 그 방향 수평 보정을 잠시 멈춰 평소 숟가락처럼 뜰 수 있게 함.
     수평 보정 코드 자체는 그대로. 보드가 판단하고 저장함. 여기서는 기록 요청과 상태 표시만 함. */
  const RECORD_DELAY_S = 3; // 한 손으로 폰을 누르고 다른 손으로 스푼을 기울일 시간
  const LV_ACTIVE = 5, MODE_CONTROL = 4; // 펌웨어의 '작동 중' 단계, /test 20초 시험
  const ui = Spoon.ui;      // app.js 의 시트·토스트 (없으면 이 기능을 숨김)
  const eatItem = document.getElementById('itemEat');
  let last = null;          // 마지막으로 받은 보드 상태
  let eatBusy = false;    // 기록 요청 중

  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  const byId = (id) => document.getElementById(id);
  const supportsEat = (s) => !!s && typeof s.eatOn === 'boolean' && typeof s.eatAngle === 'number';
  const errText = (e) =>
    e && (e.name === 'TypeError' || e.name === 'AbortError' || e.name === 'TimeoutError')
      ? '스푼 응답이 없어요. 와이파이 연결을 확인하세요.'
      : (e && e.message) || '요청하지 못했어요';
  // 지금 손잡이가 숙여진 각도: 방향을 기록했으면 그 방향, 아니면 가장 크게 기운 쪽
  const tiltNow = (s) => (s.eatSet ? Math.max(0, s.eatTilt) : Math.max(Math.abs(s.dRoll), Math.abs(s.dPitch)));

  function eatSummary(s) {
    if (!s.eatSet) return '각도 기록 필요';
    return s.eatOn ? `${s.eatAngle}°` : '꺼짐';
  }

  function renderEatItem() {
    if (!eatItem) return;
    const show = online && !!ui && supportsEat(last);
    eatItem.style.display = show ? '' : 'none';
    if (show) byId('valEat').textContent = eatSummary(last);
  }

  const sheetOpen = () => !!byId('eatSheet') && byId('optionLayer').classList.contains('is-open');

  function eatNote(text) {
    const el = byId('eatNote');
    if (el) el.textContent = text;
  }

  function updateSheet(s) {
    if (!sheetOpen() || !supportsEat(s)) return;
    const live = byId('eatLive');
    let text = '수평 유지 중';
    let cls = 'is-on';
    if (!s.eatSet) { text = '각도 기록 필요'; cls = ''; }
    else if (!s.eatOn) { text = '꺼짐 (항상 보정)'; cls = ''; }
    else if (s.level !== LV_ACTIVE && s.mode !== MODE_CONTROL) { text = `수평 보정 ${s.levelText}`; cls = ''; }
    else if (s.eating) { text = '식사 중 · 숙인 방향 보정 멈춤'; cls = 'is-busy'; }
    live.textContent = text;
    live.className = cls;
    byId('eatTiltNow').textContent = `${tiltNow(s).toFixed(0)}°`;
    byId('eatAngleVal').textContent = s.eatSet ? `${s.eatAngle}°` : '기록 없음';
    const rec = byId('optActions').querySelector('.sheet-btn:last-child');
    if (rec && !eatBusy) rec.textContent = s.eatSet ? '다시 기록' : '지금 각도로 기록';
  }

  function applyState(s) {
    last = s;
    renderEatItem();
    updateSheet(s);
  }

  // 기록 버튼 → 3초 셈 → 그때의 손잡이 기울기를 보드에 기록
  async function recordAngle() {
    if (eatBusy || !last) return;
    eatBusy = true;
    const sheet = byId('eatSheet');
    const btn = byId('optActions').querySelector('.sheet-btn:last-child');
    const stillHere = () => sheet.isConnected && sheetOpen(); // 시트를 닫거나 다시 열면 이 기록은 취소
    try {
      for (let i = RECORD_DELAY_S; i > 0; i--) {
        if (!stillHere()) return;
        btn.textContent = `${i}초 뒤 기록…`;
        eatNote(`밥을 뜰 때처럼 손잡이를 숙이고 멈추세요… ${i}`);
        await sleep(1000);
      }
      if (!stillHere()) return;
      btn.textContent = '기록 중…';
      const s = await request('/api/eat', { action: 'learn' }); // 기록하면 기능도 켜짐
      eatNote(`${s.eatAngle}°로 기록했어요. 손잡이를 ${s.eatStart}° 넘게 숙이면 그 방향 보정을 잠시 멈춰요.`);
      ui.toast('식사 각도를 기록했어요');
      eatBusy = false;
      applyState(s);
    } catch (e) {
      eatNote(errText(e));
    } finally {
      eatBusy = false;
      if (btn.isConnected && last) btn.textContent = last.eatSet ? '다시 기록' : '지금 각도로 기록';
    }
  }

  function openEatSheet() {
    if (!ui) return;
    if (!online || !supportsEat(last)) {
      ui.toast('스푼과 연결되면 사용할 수 있어요');
      return;
    }
    ui.showOptionSheet({
      title: '식사 각도',
      desc: '밥을 뜰 때 손잡이를 숙이는 각도를 기록해 주세요. 그 각도 가까이 숙이면 앞뒤 보정을 잠시 멈춰 평소 숟가락처럼 뜰 수 있어요. 다시 들면 보정이 바로 돌아와요.',
      body: `
        <div id="eatSheet">
          <div class="info-box">
            <div class="info-row"><span>지금 손잡이 숙임</span><b id="eatTiltNow" class="eat-tilt"></b></div>
            <div class="info-row"><span>기록한 식사 각도</span><b id="eatAngleVal"></b></div>
            <div class="info-row"><span>지금 상태</span><b id="eatLive"></b></div>
          </div>
          <p class="eat-note" id="eatNote" role="status"></p>
        </div>`,
      actions: [
        { label: '닫기', kind: 'soft' },
        {
          label: last.eatSet ? '다시 기록' : '지금 각도로 기록',
          onClick() {
            recordAngle();
            return false; // 시트를 닫지 않음
          },
        },
      ],
      onMount() {
        eatNote(`버튼을 누르고 ${RECORD_DELAY_S}초 안에 밥을 뜰 때처럼 손잡이를 숙이세요 (20~60°).`);
        updateSheet(last);
      },
    });
  }

  if (eatItem && ui) {
    eatItem.addEventListener('click', openEatSheet);
    eatItem.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        openEatSheet();
      }
    });
  }

  // 설정 → 측정 → '설정 초기화': 보드에 저장된 식사 각도도 지우고 기능은 켜 둠
  Spoon.on('settingsReset', async () => {
    if (!online || !supportsEat(last)) return;
    try {
      await request('/api/eat', { action: 'forget' });
      applyState(await request('/api/eat', { action: 'on' }));
    } catch {
      /* 연결이 끊긴 경우: 앱 설정만 초기화됨 */
    }
  });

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
    applyState(s);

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
    renderEatItem();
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
    renderEatItem();
  });
  Spoon.on('connect', () => {
    userDisconnected = false;
  });

  poll();
})();
