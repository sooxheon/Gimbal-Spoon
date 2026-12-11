/* =========================================================
   온결 스푼 – 웹 프런트 동작 (app.js)
   - 상단 상태바: 실제 시간 + 배터리
   - 스플래시 스마트 애니메이트 → 홈
   - 하단 탭 화면 전환
   - 식사 기록: 0초부터 1초씩 올라가는 타이머 + 실시간 파형, 기록 저장
   - 주간 리포트 차트 / 공유 시트
   - 설정: 프로필, 기기 관리, 사용하는 손, 자동 기록, 단위, 알림, 내보내기, 개인정보, 도움말
   - 기기 연동용 API: window.Spoon (맨 아래 참고)
   - 실제 스푼 연결은 device-link.js 가 이 API 로 처리
   ========================================================= */
(() => {
  'use strict';

  /* ---------- 설정값 ---------- */
  const CONFIG = {
    // 측정 중 가짜 센서값 + 리포트 예시 값.
    // 스푼 기기에 연결되면(device-link.js) 측정값은 자동으로 실제 값을 쓰고, 이 설정은 리포트 예시에만 영향을 줌.
    DEMO_MODE: true,

    // 문의 메일 주소 (비워두면 받는 사람 없이 메일 앱이 열림)
    SUPPORT_EMAIL: '',

    // 피그마 프로토타입 타이밍
    SPLASH_MORPH_DELAY: 100,  // Component 6: After delay 0.1s
    SPLASH_MORPH_MS: 600,     // Smart animate 0.6s ease-out
    SPLASH_HOLD_MS: 1800,     // 화면: After delay 1.8s
    SPLASH_EXIT_MS: 800,      // → 홈 Smart animate 0.8s ease-out

    FRAME_W: 402,             // iPhone 17
    FRAME_H: 874,
  };

  const STORE_KEY = 'ongyeol-spoon:settings';
  const HISTORY_KEY = 'ongyeol-spoon:history';
  const G = 9.80665; // 1g = 9.80665 m/s²

  const $ = (sel, root = document) => root.querySelector(sel);
  const $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  const clamp = (v, min, max) => Math.min(max, Math.max(min, v));
  const esc = (s) =>
    String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  const reduceMotion = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

  const app = $('#app');

  /* =========================================================
     저장소 (브라우저 localStorage – 실패해도 앱은 동작)
     ========================================================= */
  const store = {
    get(key, fallback) {
      try {
        const v = localStorage.getItem(key);
        return v ? JSON.parse(v) : fallback;
      } catch {
        return fallback;
      }
    },
    set(key, value) {
      try {
        localStorage.setItem(key, JSON.stringify(value));
      } catch {
        /* 저장 불가 환경(시크릿 모드 등)은 무시 */
      }
    },
    remove(key) {
      try {
        localStorage.removeItem(key);
      } catch {
        /* 무시 */
      }
    },
  };

  const DEFAULT_SETTINGS = {
    name: '사용자',
    bio: '나의 식사 관찰 일지',
    hand: 'right',       // right | left | both
    sensitivity: 'high', // high | mid | low  (짐벌 스푼 반응 민감도)
    autoRecord: true,
    unit: 'g',           // g | ms2
    notify: 3,           // 0(끄기) | 1 | 2 | 3
    nameSet: false,      // 사용자가 '프로필 수정'에서 직접 이름을 저장했는지
  };

  const savedSettings = store.get(STORE_KEY, {});
  // 예전 버전은 기본 이름까지 함께 저장해 뒀음 → 직접 바꾼 이름(nameSet)이 아니면 기본 이름 사용
  if (!savedSettings.nameSet) {
    delete savedSettings.name;
    delete savedSettings.nameSet;
  }
  const settings = { ...DEFAULT_SETTINGS, ...savedSettings };
  const saveSettings = () => store.set(STORE_KEY, settings);

  let history = store.get(HISTORY_KEY, []);
  const saveHistory = () => store.set(HISTORY_KEY, history);

  const device = {
    alias: '온결 스푼',
    model: 'Gimbal 225496156',
    connected: true,
    battery: 82,
    firmware: '1.2.0',
  };

  /* =========================================================
     iPhone 17 프레임 크기 맞추기 (PC 에서 창이 작으면 비율 유지 축소)
     ========================================================= */
  const isFramed = () => window.matchMedia('(min-width: 520px)').matches;

  function fitFrame() {
    if (!isFramed()) {
      app.style.removeProperty('--app-scale');
      return;
    }
    const pad = 48;
    const s = Math.min(1, (window.innerWidth - pad) / CONFIG.FRAME_W, (window.innerHeight - pad) / CONFIG.FRAME_H);
    app.style.setProperty('--app-scale', s.toFixed(4));
  }

  // 화면 좌표 → 앱 내부 좌표 비율 (축소되어 있으면 1보다 작음)
  const appScale = () => app.getBoundingClientRect().width / app.offsetWidth || 1;

  window.addEventListener('resize', fitFrame);

  /* =========================================================
     상단 상태바 – 시간 + 배터리
     ========================================================= */
  function renderClock() {
    const d = new Date();
    const h = d.getHours() % 12 || 12;
    $('#sbTime').textContent = `${h}:${String(d.getMinutes()).padStart(2, '0')}`;
  }

  function startClock() {
    renderClock();
    const msToNextMinute = 60000 - (Date.now() % 60000) + 50;
    setTimeout(() => {
      renderClock();
      setInterval(renderClock, 60000);
    }, msToNextMinute);
  }

  const BATTERY_FULL_W = 21.0522;

  function renderBattery(level, charging) {
    const icon = $('#sbBattery');
    const lv = clamp(level, 0, 1);
    $('#sbBatteryLevel').setAttribute('width', (BATTERY_FULL_W * Math.max(lv, 0.06)).toFixed(2));
    icon.classList.toggle('is-low', lv <= 0.2 && !charging);
    icon.classList.toggle('is-charging', !!charging);
    icon.setAttribute('aria-label', `배터리 ${Math.round(lv * 100)}%${charging ? ', 충전 중' : ''}`);
    icon.querySelector('title')?.remove();
    const title = document.createElementNS('http://www.w3.org/2000/svg', 'title');
    title.textContent = `배터리 ${Math.round(lv * 100)}%`;
    icon.prepend(title);
  }

  async function startBattery() {
    // Chrome(PC·안드로이드)은 실제 배터리, 지원 안 하는 브라우저(iOS 사파리 등)는 가득 찬 상태로 표시
    if (!navigator.getBattery) {
      renderBattery(1, false);
      return;
    }
    try {
      const b = await navigator.getBattery();
      const update = () => renderBattery(b.level, b.charging);
      update();
      b.addEventListener('levelchange', update);
      b.addEventListener('chargingchange', update);
    } catch {
      renderBattery(1, false);
    }
  }

  /* =========================================================
     단위 (g ↔ m/s²)
     ========================================================= */
  const unitLabel = () => (settings.unit === 'g' ? 'g' : 'm/s²');
  const unitName = () => (settings.unit === 'g' ? '가속도 (g)' : 'm/s²');
  const fmtAmp = (g, digits = 2) => (settings.unit === 'g' ? g : g * G).toFixed(digits);

  /* =========================================================
     화면 전환
     ========================================================= */
  const screens = Object.fromEntries($$('.screen').map((el) => [el.dataset.screen, el]));
  const tabs = $$('.tab');
  let currentScreen = 'home';

  function showScreen(name) {
    if (!screens[name] || name === currentScreen) return;
    screens[currentScreen].classList.remove('is-active');
    screens[name].classList.add('is-active');
    screens[name].scrollTop = 0;
    tabs.forEach((t) => {
      const on = t.dataset.target === name;
      t.classList.toggle('is-active', on);
      if (on) t.setAttribute('aria-current', 'page');
      else t.removeAttribute('aria-current');
    });
    currentScreen = name;
    if (name === 'report') renderReport(); // 들어올 때마다 막대 애니메이션
  }

  tabs.forEach((tab) => tab.addEventListener('click', () => showScreen(tab.dataset.target)));

  /* =========================================================
     홈
     ========================================================= */
  const homeData = { freq: 4.2, g: 0.18 }; // 오늘 기록이 없을 때 보여줄 값 (피그마)

  function callName(full) {
    const n = (full || '').trim();
    // 한글 세 글자 이름이면 성을 빼고 부르기 (홍길동 → 길동)
    // 단, 기본 이름 '사용자'는 그대로 (→ '용자'가 되지 않도록)
    if (n === DEFAULT_SETTINGS.name) return n;
    return /^[가-힣]{3}$/.test(n) ? n.slice(1) : n;
  }

  function renderHome() {
    const d = new Date();
    const days = ['일', '월', '화', '수', '목', '금', '토'];
    $('#todayDate').textContent = `${d.getMonth() + 1}월 ${d.getDate()}일 ${days[d.getDay()]}요일`;
    $('#greeting').innerHTML = `${esc(callName(settings.name))}님, 오늘 식사는<br />어떠셨나요?`;

    // 오늘 측정 기록이 있으면 평균으로 표시
    const todayKey = d.toDateString();
    const today = history.filter((r) => new Date(r.startedAt).toDateString() === todayKey && r.sampleCount > 0);
    const freq = today.length ? today.reduce((a, r) => a + r.avgFrequencyHz, 0) / today.length : homeData.freq;
    const g = today.length ? today.reduce((a, r) => a + r.avgIntensityG, 0) / today.length : homeData.g;
    $('#todayFreq').textContent = freq.toFixed(1);
    $('#todayAmp').textContent = fmtAmp(g);
  }

  /* =========================================================
     타이머 – 0초부터 1초씩 증가 (시계 기준이라 오차가 쌓이지 않음)
     ========================================================= */
  const Timer = {
    el: $('#timer'),
    accumulated: 0,
    startedAt: 0,
    running: false,
    tickId: null,
    lastShown: -1,

    get elapsedMs() {
      return this.accumulated + (this.running ? Date.now() - this.startedAt : 0);
    },
    get seconds() {
      return Math.floor(this.elapsedMs / 1000);
    },
    start() {
      if (this.running) return;
      this.running = true;
      this.startedAt = Date.now();
      this.tickId = setInterval(() => this.render(), 200);
      this.render();
    },
    pause() {
      if (!this.running) return;
      this.accumulated += Date.now() - this.startedAt;
      this.running = false;
      clearInterval(this.tickId);
      this.render();
    },
    reset() {
      this.pause();
      this.accumulated = 0;
      this.lastShown = -1;
      this.render();
    },
    render() {
      const s = this.seconds;
      if (s === this.lastShown) return;
      this.lastShown = s;
      this.el.textContent = formatTime(s);
    },
  };

  function formatTime(totalSec) {
    const h = Math.floor(totalSec / 3600);
    const m = Math.floor((totalSec % 3600) / 60);
    const s = totalSec % 60;
    const mm = String(m).padStart(2, '0');
    const ss = String(s).padStart(2, '0');
    return h > 0 ? `${h}:${mm}:${ss}` : `${mm}:${ss}`;
  }

  /* =========================================================
     파형 – 피그마 Wave 컴포넌트(12px 간격 곡선)를 실시간으로 그림
     ========================================================= */
  const Wave = {
    path: $('#wavePath'),
    level: 0,
    target: 0,
    intensity: 1,
    t: 0,
    frozen: false,
    rafId: null,
    lastTs: 0,

    build() {
      const mid = 60;
      const step = 12;
      let x = 4;
      let prevY = mid;
      let d = `M${x} ${mid}`;
      let i = 0;
      for (let px = 14; px <= 302; px += step, i++) {
        const env =
          0.6 +
          0.28 * Math.sin(i * 0.55 + this.t * 2.2) +
          0.17 * Math.cos(i * 0.21 - this.t * 1.35);
        const amp = 34 * clamp(env, 0.25, 1) * this.intensity * this.level;
        const y = i % 2 === 0 ? mid - amp : mid + amp;
        const cx = (x + px) / 2;
        d += ` C${cx} ${prevY.toFixed(2)} ${cx} ${y.toFixed(2)} ${px} ${y.toFixed(2)}`;
        x = px;
        prevY = y;
      }
      const cx = (x + 316) / 2;
      d += ` C${cx} ${prevY.toFixed(2)} ${cx} ${mid} 316 ${mid}`;
      this.path.setAttribute('d', d);
    },

    loop(ts) {
      const dt = this.lastTs ? Math.min((ts - this.lastTs) / 1000, 0.05) : 0;
      this.lastTs = ts;
      if (!this.frozen) this.t += dt;
      this.level += (this.target - this.level) * 0.08;
      this.build();
      if (this.target === 0 && this.level < 0.002) {
        this.level = 0;
        this.build();
        this.rafId = null;
        this.lastTs = 0;
        return;
      }
      this.rafId = requestAnimationFrame((t) => this.loop(t));
    },

    ensureLoop() {
      if (!this.rafId) this.rafId = requestAnimationFrame((t) => this.loop(t));
    },
    start() {
      this.frozen = false;
      this.target = 1;
      this.ensureLoop();
    },
    freeze(on) {
      this.frozen = on;
    },
    stop() {
      this.frozen = false;
      this.target = 0;
      this.ensureLoop();
    },
  };

  /* =========================================================
     측정 (식사 기록)
     ========================================================= */
  const mealPage = $('#mealPage');
  const pauseLabel = $('#pauseLabel');
  let measureState = 'idle'; // idle | running | paused
  let measureStartedAt = null;
  let samples = [];
  let demoId = null;
  let lastLive = { freq: 0, g: 0.18 };

  function startMeasurement({ auto = false } = {}) {
    if (!device.connected) {
      toast('스푼이 연결되어 있지 않아요. 설정 → 기기 관리에서 연결해 주세요');
      return false;
    }
    measureState = 'running';
    measureStartedAt = new Date();
    samples = [];
    mealPage.classList.add('is-measuring');
    mealPage.classList.remove('is-paused');
    pauseLabel.textContent = '일시정지';
    Timer.reset();
    Timer.start();
    Wave.start();
    if (CONFIG.DEMO_MODE && !device.realSensor) startDemo(); // 실제 기기가 연결되면 가짜 값 대신 기기 값 사용
    if (auto) {
      showScreen('meal');
      toast('스푼 움직임이 감지되어 측정을 시작했어요');
    }
    emit('start', { auto });
    return true;
  }

  function togglePause() {
    if (measureState === 'running') {
      measureState = 'paused';
      Timer.pause();
      Wave.freeze(true);
      mealPage.classList.add('is-paused');
      pauseLabel.textContent = '계속하기';
      emit('pause');
    } else if (measureState === 'paused') {
      measureState = 'running';
      Timer.start();
      Wave.freeze(false);
      mealPage.classList.remove('is-paused');
      pauseLabel.textContent = '일시정지';
      emit('resume');
    }
  }

  function stopMeasurement() {
    const result = summarize();
    measureState = 'idle';
    Timer.pause();
    stopDemo();
    Wave.stop();
    mealPage.classList.remove('is-measuring', 'is-paused');
    Timer.reset();

    if (result.durationSec >= 1) {
      history.push({
        id: Date.now(),
        startedAt: result.startedAt,
        durationSec: result.durationSec,
        sampleCount: result.sampleCount,
        avgFrequencyHz: result.avgFrequencyHz,
        avgIntensityG: result.avgIntensityG,
        hand: settings.hand,
        sensitivity: settings.sensitivity,
      });
      saveHistory();
      renderHome();
      toast(`측정 기록을 저장했어요 (${formatTime(result.durationSec)})`);
    }
    emit('end', result);
  }

  function summarize() {
    const n = samples.length;
    const avg = (key) => (n ? samples.reduce((a, s) => a + s[key], 0) / n : 0);
    // 주파수는 뚜렷한 떨림이 잡힌 순간(0 Hz 초과)만 평균
    const withFreq = samples.filter((s) => s.freq > 0);
    const avgFreq = withFreq.length ? withFreq.reduce((a, s) => a + s.freq, 0) / withFreq.length : 0;
    return {
      startedAt: (measureStartedAt || new Date()).toISOString(),
      durationSec: Timer.seconds,
      sampleCount: n,
      avgFrequencyHz: +avgFreq.toFixed(2),
      avgIntensityG: +avg('g').toFixed(3),
      samples: samples.slice(),
    };
  }

  $('#btnStart').addEventListener('click', () => startMeasurement());
  $('#btnPause').addEventListener('click', togglePause);
  $('#btnStop').addEventListener('click', stopMeasurement);

  /* 실시간 값 표시 */
  function renderLive() {
    $('#liveFreq').textContent = lastLive.freq.toFixed(1);
    $('#liveAmp').textContent = fmtAmp(lastLive.g);
  }

  function setLive(freqHz, intensityG) {
    // 식사 자동 기록: 측정 중이 아닐 때 스푼에서 값이 들어오면 자동으로 측정 시작
    if (measureState === 'idle' && settings.autoRecord && device.connected && !setLive.fromDemo) {
      startMeasurement({ auto: true });
    }
    if (Number.isFinite(freqHz)) lastLive.freq = freqHz;
    if (Number.isFinite(intensityG)) {
      lastLive.g = intensityG;
      Wave.intensity = clamp(intensityG / 0.18, 0.35, 1.4);
    }
    renderLive();
    if (measureState === 'running') {
      samples.push({ t: Timer.elapsedMs, freq: lastLive.freq, g: lastLive.g });
    }
  }

  /* 데모용 가짜 센서 (기기 연동 전) */
  function startDemo() {
    stopDemo();
    let f = 4.2;
    let g = 0.18;
    demoId = setInterval(() => {
      if (measureState !== 'running') return;
      f = clamp(f + (Math.random() - 0.5) * 0.4, 3.2, 5.6);
      g = clamp(g + (Math.random() - 0.5) * 0.03, 0.08, 0.3);
      setLive.fromDemo = true;
      setLive(f, g);
      setLive.fromDemo = false;
    }, 500);
  }

  function stopDemo() {
    clearInterval(demoId);
    demoId = null;
  }

  /* =========================================================
     주간 리포트 – ◀ ▶ 로 주 단위 이동
     - 한 주 = 오늘을 포함한 최근 7일, 이전 주는 7일씩 거슬러 올라감
     - 저장된 측정 기록이 있는 날은 실제 값, 없는 날은 DEMO_MODE 일 때 예시 값
     ========================================================= */
  const MAX_WEEKS_BACK = 11; // 이번 주 포함 최대 12주
  let weekOffset = 0;        // 0 = 이번 주, 1 = 지난주 ...
  let selectedDay = null;    // 막대를 눌러 고른 날 (없으면 마지막 날)
  let reportData = null;

  const SLOTS = [
    { meal: '아침', range: '07–10시', from: 7, to: 11 },
    { meal: '점심', range: '11–14시', from: 11, to: 15 },
    { meal: '저녁', range: '17–20시', from: 17, to: 21 },
  ];

  // 이번 주 예시 값 = 피그마 디자인 값
  const DESIGN_WEEK = { g: [0.24, 0.23, 0.22, 0.2, 0.21, 0.19, 0.18], slots: [0.18, 0.21, 0.24], freq: 4.4, minutes: 18 };

  const DAY_MS = 86400000;
  const startOfDay = (d) => new Date(d.getFullYear(), d.getMonth(), d.getDate());
  const addDays = (d, n) => new Date(d.getFullYear(), d.getMonth(), d.getDate() + n);
  const fmtMD = (d) => `${d.getMonth() + 1}월 ${d.getDate()}일`;
  const avgOf = (arr, key) => arr.reduce((a, r) => a + r[key], 0) / arr.length;

  // 주마다 항상 같은 예시 값이 나오도록 하는 난수
  function seeded(seed) {
    let a = seed >>> 0;
    return () => {
      a = (a + 0x6d2b79f5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  function buildWeek(offset) {
    const today = startOfDay(new Date());
    const end = addDays(today, -7 * offset);
    const start = addDays(end, -6);
    const endExcl = addDays(end, 1);
    const rand = seeded(Math.round(start.getTime() / DAY_MS));
    const demo = CONFIG.DEMO_MODE;
    const base = 0.2 + offset * 0.006; // 예전 주일수록 살짝 높게 (점점 좋아지는 흐름)

    const recs = history.filter((r) => {
      const t = new Date(r.startedAt);
      return t >= start && t < endExcl && r.sampleCount > 0;
    });

    const days = [];
    for (let i = 0; i < 7; i++) {
      const date = addDays(start, i);
      const dayRecs = recs.filter((r) => startOfDay(new Date(r.startedAt)).getTime() === date.getTime());
      const rg = rand();
      const rf = rand();
      const rm = rand();
      if (dayRecs.length) {
        days.push({
          date,
          real: true,
          count: dayRecs.length,
          g: avgOf(dayRecs, 'avgIntensityG'),
          freq: avgOf(dayRecs, 'avgFrequencyHz'),
          minutes: avgOf(dayRecs, 'durationSec') / 60,
        });
      } else if (demo) {
        const first = offset === 0;
        days.push({
          date,
          real: false,
          count: 3,
          g: first ? DESIGN_WEEK.g[i] : +clamp(base + (rg - 0.5) * 0.06 - i * 0.003, 0.1, 0.32).toFixed(2),
          freq: first ? DESIGN_WEEK.freq : 4.1 + rf * 0.7,
          minutes: first ? DESIGN_WEEK.minutes : 15 + rm * 7,
        });
      } else {
        days.push({ date, real: false, count: 0, g: null, freq: null, minutes: null });
      }
    }

    const slots = SLOTS.map((s, j) => {
      const sr = recs.filter((r) => {
        const h = new Date(r.startedAt).getHours();
        return h >= s.from && h < s.to;
      });
      const rs = rand();
      if (sr.length) return { ...s, g: avgOf(sr, 'avgIntensityG'), count: sr.length + (demo ? 7 - Math.min(7, sr.length) : 0) };
      if (demo) {
        const g = offset === 0 ? DESIGN_WEEK.slots[j] : +clamp(base - 0.03 + j * 0.03 + (rs - 0.5) * 0.03, 0.08, 0.32).toFixed(2);
        return { ...s, g, count: 7 };
      }
      return { ...s, g: null, count: 0 };
    });

    const filled = days.filter((d) => d.g != null);
    const meals = filled.reduce((a, d) => a + d.count, 0);
    const avgG = filled.length ? avgOf(filled, 'g') : null;
    const avgFreq = meals ? filled.reduce((a, d) => a + d.freq * d.count, 0) / meals : null;
    const minutes = meals ? filled.reduce((a, d) => a + d.minutes * d.count, 0) / meals : null;

    // 주 전반(앞 3일) vs 후반(뒤 3일) 비교
    let trend = 'none';
    const early = days.slice(0, 3).filter((d) => d.g != null);
    const late = days.slice(4).filter((d) => d.g != null);
    if (early.length && late.length) {
      const diff = avgOf(late, 'g') - avgOf(early, 'g');
      trend = diff < -0.01 ? 'down' : diff > 0.01 ? 'up' : 'flat';
    }

    const maxG = Math.max(0, ...filled.map((d) => d.g));
    return {
      offset,
      start,
      end,
      label: `${fmtMD(start)} ~ ${fmtMD(end)}`,
      days,
      slots,
      meals,
      avgG,
      avgFreq,
      minutes,
      trend,
      axisMaxG: Math.max(0.3, Math.ceil(maxG * 10) / 10),
    };
  }

  const TREND_TEXT = {
    down: '주 후반에 더 작은 움직임이 기록됐어요.',
    up: '주 후반에 움직임이 조금 커졌어요.',
    flat: '한 주 동안 비슷한 떨림을 유지했어요.',
    none: '이 주에는 측정 기록이 없어요.',
  };

  function weekName(offset) {
    return offset === 0 ? '이번주 평균' : offset === 1 ? '지난주 평균' : `${offset}주 전 평균`;
  }

  function renderReport({ slide = 0 } = {}) {
    const data = (reportData = buildWeek(weekOffset));
    const dash = '-';

    // 상단 주 선택
    $('#weekLabel').textContent = data.label;
    $('#weekPrev').disabled = weekOffset >= MAX_WEEKS_BACK;
    $('#weekNext').disabled = weekOffset === 0;

    // 요약
    $('#statMeals').textContent = data.meals;
    $('#statFreq').textContent = data.avgFreq != null ? data.avgFreq.toFixed(1) : dash;
    $('#statMinutes').textContent = data.minutes != null ? Math.round(data.minutes) : dash;
    $('#weekAvg').textContent = data.avgG != null ? fmtAmp(data.avgG) : dash;
    $('#weekAvgLabel').textContent = weekName(weekOffset);

    // 일별 막대 (0.3g = 78px, 피그마 비율)
    const chart = $('#barChart');
    $$('.day-col', chart).forEach((el) => el.remove());
    const PX_PER_AXIS = 78;
    const on = selectedDay ?? 6;
    data.days.forEach((d, i) => {
      const col = document.createElement('div');
      const empty = d.g == null;
      col.className = 'day-col' + (i === on ? ' is-on' : '') + (empty ? ' is-empty' : '');
      col.dataset.index = i;
      col.setAttribute('role', 'button');
      col.setAttribute('tabindex', '0');
      col.setAttribute('aria-label', `${fmtMD(d.date)} ${empty ? '기록 없음' : fmtAmp(d.g) + ' ' + unitLabel()}`);
      const h = empty ? 3 : Math.max(2, (d.g / data.axisMaxG) * PX_PER_AXIS);
      col.innerHTML =
        `<span class="day-val">${empty ? dash : fmtAmp(d.g)}</span>` +
        `<div class="day-bar" style="height:${h.toFixed(1)}px;animation-delay:${i * 40}ms"></div>` +
        `<span class="day-date">${d.date.getDate()}</span>`;
      chart.appendChild(col);
    });
    $('#axisTop').textContent = fmtAmp(data.axisMaxG, 1);

    // 관찰 문구
    const note = $('#weekNoteWrap');
    note.className = `week-note is-${data.trend}`;
    $('#weekNote').textContent = TREND_TEXT[data.trend];

    // 시간대별
    const counts = data.slots.map((s) => s.count);
    const total = counts.reduce((a, c) => a + c, 0);
    $('#timeSub').textContent =
      total === 0 ? '기록 없음' : counts.every((c) => c === counts[0]) ? `평균 세기 · 각 ${counts[0]}회` : `평균 세기 · 총 ${total}회`;
    $('#timeRows').innerHTML = data.slots
      .map(
        (s) => `
        <div class="time-row">
          <span class="time-meal">${s.meal}</span>
          <span class="time-range">${s.range}</span>
          <span class="time-track"><span class="time-fill" style="display:block;width:${s.g == null ? 0 : clamp((s.g / 0.29) * 100, 0, 100).toFixed(1)}%"></span></span>
          <span class="time-val">${s.g == null ? dash : `${fmtAmp(s.g)} ${unitLabel()}`}</span>
        </div>`
      )
      .join('');

    // 주를 넘길 때 살짝 밀려 들어오는 효과
    if (slide && !reduceMotion) {
      $('.report-body').animate(
        [
          { opacity: 0.3, transform: `translateX(${slide * 24}px)` },
          { opacity: 1, transform: 'translateX(0)' },
        ],
        { duration: 260, easing: 'cubic-bezier(0, 0, 0.58, 1)' }
      );
    }
  }

  function goWeek(delta) {
    const next = clamp(weekOffset + delta, 0, MAX_WEEKS_BACK);
    if (next === weekOffset) return;
    weekOffset = next;
    selectedDay = null;
    // ◀(이전 주)는 왼쪽에서, ▶(다음 주)는 오른쪽에서 들어옴
    renderReport({ slide: delta > 0 ? -1 : 1 });
  }

  $('#weekPrev').addEventListener('click', () => goWeek(1));
  $('#weekNext').addEventListener('click', () => goWeek(-1));

  // 막대를 누르면 그날 값 표시
  function selectDay(col) {
    selectedDay = +col.dataset.index;
    $$('.day-col', $('#barChart')).forEach((c) => c.classList.toggle('is-on', c === col));
  }
  $('#barChart').addEventListener('click', (e) => {
    const col = e.target.closest('.day-col');
    if (col) selectDay(col);
  });
  $('#barChart').addEventListener('keydown', (e) => {
    const col = e.target.closest('.day-col');
    if (col && (e.key === 'Enter' || e.key === ' ')) {
      e.preventDefault();
      selectDay(col);
    }
  });

  // 리포트 화면에서 좌우로 밀어도 주 이동 (폰)
  (() => {
    const area = $('.report-body');
    let sx = 0;
    let sy = 0;
    area.addEventListener('touchstart', (e) => {
      sx = e.touches[0].clientX;
      sy = e.touches[0].clientY;
    }, { passive: true });
    area.addEventListener('touchend', (e) => {
      const dx = e.changedTouches[0].clientX - sx;
      const dy = e.changedTouches[0].clientY - sy;
      if (Math.abs(dx) > 60 && Math.abs(dx) > Math.abs(dy) * 1.5) goWeek(dx > 0 ? 1 : -1);
    });
  })();

  function reportText() {
    const d = reportData;
    const avg = d.avgG != null ? `${fmtAmp(d.avgG)} ${unitLabel()}` : '기록 없음';
    return (
      `[온결 스푼 주간 리포트]\n${d.label}\n` +
      `${weekName(d.offset)} 떨림 세기: ${avg}\n` +
      `식사 ${d.meals}회 · 평균 주파수 ${d.avgFreq != null ? d.avgFreq.toFixed(1) : '-'}Hz · 한 끼 평균 ${d.minutes != null ? Math.round(d.minutes) : '-'}분`
    );
  }

  /* =========================================================
     바텀시트 공통
     ========================================================= */
  let openLayer = null;

  function openSheet(layer) {
    if (openLayer && openLayer !== layer) closeSheet(openLayer);
    layer.classList.add('is-open');
    layer.setAttribute('aria-hidden', 'false');
    openLayer = layer;
    app.classList.add('has-sheet');
  }

  function closeSheet(layer = openLayer) {
    if (!layer) return;
    layer.classList.remove('is-open');
    layer.setAttribute('aria-hidden', 'true');
    if (openLayer === layer) openLayer = null;
    if (!openLayer) app.classList.remove('has-sheet');
  }

  $$('.sheet-layer').forEach((layer) =>
    $$('[data-close]', layer).forEach((el) => el.addEventListener('click', () => closeSheet(layer)))
  );
  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') closeSheet();
  });

  /* 설정용 시트에 내용 채우기 */
  const optLayer = $('#optionLayer');
  // 피그마 민감도 시트(iPhone 17 - 8)의 체크박스 / 화살표
  const checkboxHtml = (on) =>
    `<span class="choice-check"><img src="assets/icons/checkbox-${on ? 'on' : 'off'}.svg" width="20" height="20" alt="" /></span>`;
  const CHEVRON_HTML =
    '<span class="choice-check"><svg width="13" height="13" viewBox="0 0 13 13" fill="none" aria-hidden="true"><path d="M4.875 9.75L8.125 6.5L4.875 3.25" stroke="#758078" stroke-width="1.7" stroke-linecap="round"/></svg></span>';

  /**
   * @param {object} o
   * @param {string} o.title
   * @param {string} [o.desc]
   * @param {string} [o.body]  HTML
   * @param {{label:string, kind?:'soft'|'danger', onClick?:Function, close?:boolean}[]} [o.actions]
   * @param {Function} [o.onMount]
   */
  function showOptionSheet({ title, desc = '', body = '', actions = [], onMount }) {
    $('#optTitle').textContent = title;
    $('#optDesc').textContent = desc;
    $('#optBody').innerHTML = body;
    const wrap = $('#optActions');
    wrap.innerHTML = '';
    actions.forEach((a) => {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'sheet-btn' + (a.kind ? ` is-${a.kind}` : '') + (a.size ? ` is-${a.size}` : '');
      btn.textContent = a.label;
      btn.addEventListener('click', () => {
        const keepOpen = a.onClick ? a.onClick() === false : false;
        if (!keepOpen && a.close !== false) closeSheet(optLayer);
      });
      wrap.appendChild(btn);
    });
    openSheet(optLayer);
    if (onMount) onMount($('#optBody'));
  }

  /**
   * 선택지 시트 (피그마 민감도 시트 스타일로 통일)
   * - mode 'select': 체크박스로 고르고 '닫기'로 닫음 (시트는 열린 채로 유지)
   * - mode 'action': 항목을 누르면 바로 실행 후 닫음 (오른쪽 화살표)
   * @param {{value:any, label:string, hint?:string, icon?:string}[]} o.options  icon = 이미지 경로
   */
  function choose({ title, desc, options, value, onSelect, mode = 'select' }) {
    const isSelect = mode === 'select';
    const same = (a, b) => String(a) === String(b);
    const body =
      `<div class="choice-list"${isSelect ? ` role="radiogroup" aria-label="${esc(title)}"` : ''}>` +
      options
        .map((o) => {
          const on = isSelect && same(o.value, value);
          return `
        <button type="button" class="choice-item${o.hint ? ' has-hint' : ''}" data-value="${esc(o.value)}"${
            isSelect ? ` role="radio" aria-checked="${on}"` : ''
          }>
          ${o.icon ? `<img class="choice-icon" src="${o.icon}" width="24" height="24" alt="" />` : ''}
          <span class="choice-text">
            <span class="choice-label">${esc(o.label)}</span>
            ${o.hint ? `<small>${esc(o.hint)}</small>` : ''}
          </span>
          ${isSelect ? checkboxHtml(on) : CHEVRON_HTML}
        </button>`;
        })
        .join('') +
      '</div>';
    showOptionSheet({
      title,
      desc,
      body,
      actions: [{ label: '닫기' }],
      onMount(root) {
        const items = $$('.choice-item', root);
        items.forEach((btn) =>
          btn.addEventListener('click', () => {
            const opt = options.find((o) => same(o.value, btn.dataset.value));
            if (!isSelect) {
              closeSheet(optLayer);
              onSelect(opt.value);
              return;
            }
            if (same(opt.value, value)) return;
            value = opt.value;
            items.forEach((b) => {
              const on = b === btn;
              b.setAttribute('aria-checked', String(on));
              b.querySelector('.choice-check').outerHTML = checkboxHtml(on);
            });
            onSelect(opt.value);
          })
        );
      },
    });
  }

  /* =========================================================
     공유 시트
     ========================================================= */
  const shareLayer = $('#shareLayer');

  async function copyText(text) {
    try {
      await navigator.clipboard.writeText(text);
      return true;
    } catch {
      const ta = document.createElement('textarea');
      ta.value = text;
      ta.style.position = 'fixed';
      ta.style.opacity = '0';
      document.body.appendChild(ta);
      ta.select();
      const ok = document.execCommand('copy');
      ta.remove();
      return ok;
    }
  }

  $('#btnShare').addEventListener('click', () => openSheet(shareLayer));

  $$('[data-share]', shareLayer).forEach((btn) =>
    btn.addEventListener('click', async () => {
      const text = reportText();
      const type = btn.dataset.share;
      if (type === 'mail') {
        location.href = `mailto:?subject=${encodeURIComponent('온결 스푼 주간 리포트')}&body=${encodeURIComponent(text)}`;
      } else if (type === 'message') {
        location.href = `sms:?&body=${encodeURIComponent(text)}`;
      } else if (type === 'copy') {
        toast((await copyText(text)) ? '리포트를 복사했어요' : '복사하지 못했어요');
      }
      closeSheet(shareLayer);
    })
  );

  /* 토스트 */
  let toastTimer = null;
  function toast(msg) {
    const el = $('#toast');
    // 설정 화면이나 바텀시트에서 뜨는 알림은 모두 위쪽(상태바 아래)에 표시
    const top = currentScreen === 'settings' || !!openLayer;
    if (top !== el.classList.contains('is-top')) {
      // 위치가 바뀔 때 미끄러지는 효과 없이 바로 옮김
      el.style.transition = 'none';
      el.classList.remove('is-show');
      el.classList.toggle('is-top', top);
      void el.offsetWidth;
      el.style.transition = '';
    }
    el.textContent = msg;
    el.classList.add('is-show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.remove('is-show'), 2200);
  }

  /* =========================================================
     설정 화면
     ========================================================= */
  const HAND_LABEL = { right: '오른손', left: '왼손', both: '양손' };
  const SENS_LABEL = { high: '높음', mid: '보통', low: '낮음' };
  const NOTIFY_LABEL = { 0: '끄기', 1: '하루 1회', 2: '하루 2회', 3: '하루 3회' };
  const NOTIFY_TIMES = {
    1: ['12:00'],
    2: ['08:00', '18:00'],
    3: ['08:00', '12:30', '18:30'],
  };

  function renderSettings() {
    $('#profileName').textContent = settings.name;
    $('#profileBio').textContent = settings.bio;
    $('#valSensitivity').textContent = SENS_LABEL[settings.sensitivity];
    $('#valUnit').textContent = unitName();
    $('#valNotify').textContent = NOTIFY_LABEL[settings.notify];
    const tg = $('.toggle[data-setting="autoRecord"]');
    tg.classList.toggle('is-on', settings.autoRecord);
    tg.setAttribute('aria-checked', String(settings.autoRecord));
  }

  function renderDevice() {
    const status = device.connected
      ? `연결됨${Number.isFinite(device.battery) ? ` · 배터리 ${Math.round(device.battery)}%` : ''}`
      : '연결 안 됨';
    $('#deviceName').textContent = device.alias;
    $('#deviceStatus').textContent = status;
    $('#settingsDeviceName').textContent = device.model;
    $('#settingsDeviceStatus').textContent = status;
    $('.device-conn').classList.toggle('is-off', !device.connected);
    $('.device-pill').classList.toggle('is-off', !device.connected);
    $$('.fw-version').forEach((el) => (el.textContent = device.firmware));
  }

  function applyUnits() {
    $$('.amp-unit').forEach((el) => (el.textContent = unitLabel()));
    renderHome();
    renderLive();
    renderReport();
  }

  function updateSetting(key, value) {
    settings[key] = value;
    saveSettings();
    renderSettings();
    emit('setting', { key, value });
  }

  /* --- 각 항목 동작 --- */
  const actions = {
    profile() {
      showOptionSheet({
        title: '프로필 수정',
        desc: '홈 화면 인사말과 리포트에 표시돼요.',
        body: `
          <div class="field">
            <label for="inName">이름</label>
            <input id="inName" type="text" maxlength="12" autocomplete="name" value="${esc(settings.name)}" />
          </div>
          <div class="field">
            <label for="inBio">한 줄 소개</label>
            <input id="inBio" type="text" maxlength="20" value="${esc(settings.bio)}" />
          </div>`,
        actions: [
          { label: '취소', kind: 'soft' },
          {
            label: '저장',
            onClick() {
              const name = $('#inName').value.trim();
              if (!name) {
                $('#inName').focus();
                toast('이름을 입력해 주세요');
                return false;
              }
              settings.name = name;
              settings.nameSet = true;
              settings.bio = $('#inBio').value.trim() || DEFAULT_SETTINGS.bio;
              saveSettings();
              renderSettings();
              renderHome();
              emit('setting', { key: 'profile', value: { name: settings.name, bio: settings.bio } });
              toast('프로필을 저장했어요');
            },
          },
        ],
        onMount(root) {
          $$('input', root).forEach((inp) =>
            inp.addEventListener('keydown', (e) => {
              if (e.key === 'Enter') $('#optActions .sheet-btn:last-child').click();
            })
          );
        },
      });
    },

    device() {
      const status = device.connected
        ? '<span class="is-on">연결됨</span>'
        : '<span class="is-off">연결 안 됨</span>';
      showOptionSheet({
        title: '기기 관리',
        desc: device.model,
        body: `
          <div class="info-box">
            <div class="info-row"><span>상태</span><b>${status}</b></div>
            <div class="info-row"><span>배터리</span><b>${device.connected ? Math.round(device.battery) + '%' : '-'}</b></div>
            <div class="info-row"><span>펌웨어</span><b>${esc(device.firmware)}</b></div>
            <div class="info-row"><span>민감도</span><b>${SENS_LABEL[settings.sensitivity]}</b></div>
            ${device.connected && device.leveling ? `<div class="info-row"><span>수평 보정</span><b>${esc(device.leveling)}</b></div>` : ''}
          </div>`,
        actions: [
          {
            label: '펌웨어 확인',
            kind: 'soft',
            onClick() {
              toast(`최신 버전(${device.firmware})을 사용 중이에요`);
              return false;
            },
          },
          device.connected
            ? {
                label: '연결 해제',
                kind: 'danger',
                onClick() {
                  if (measureState !== 'idle') stopMeasurement();
                  setDevice({ connected: false });
                  emit('disconnect');
                  toast('스푼 연결을 해제했어요');
                },
              }
            : {
                label: '다시 연결',
                onClick() {
                  setDevice({ connected: true });
                  emit('connect');
                  toast('스푼이 연결되었어요');
                },
              },
        ],
      });
    },

    // 피그마: iPhone 17 - 8 (민감도 시트) – 체크박스로 고르고 '닫기'로 닫음
    sensitivity() {
      choose({
        title: '민감도',
        desc: '민감도가 높을수록 떨림에 더 민감하게 반응합니다.',
        value: settings.sensitivity,
        options: ['high', 'mid', 'low'].map((v) => ({
          value: v,
          label: SENS_LABEL[v],
          icon: `assets/icons/signal-${v}.svg`,
        })),
        onSelect: (v) => {
          updateSetting('sensitivity', v);
          toast(`민감도를 ${SENS_LABEL[v]}(으)로 바꿨어요`);
        },
      });
    },

    // 설정 → 측정 맨 아래: 설정을 처음 상태로 (식사 기록·프로필은 그대로)
    resetSettings() {
      showOptionSheet({
        title: '설정 초기화',
        desc: '설정을 처음 상태로 되돌릴까요?',
        body: `
          <div class="info-box">
            <p><b>처음 상태로</b> 민감도(${SENS_LABEL[DEFAULT_SETTINGS.sensitivity]}), 식사 각도(기록 지움), 식사 자동 기록(켜짐), 떨림 세기 단위(g), 식사 알림(${NOTIFY_LABEL[DEFAULT_SETTINGS.notify]}), 사용하는 손</p>
            <p><b>그대로</b> 식사 기록, 프로필, 스푼 영점·축 설정</p>
          </div>`,
        actions: [
          { label: '취소', kind: 'soft' },
          {
            label: '초기화',
            kind: 'danger',
            onClick() {
              const keep = { name: settings.name, bio: settings.bio, nameSet: settings.nameSet };
              Object.assign(settings, DEFAULT_SETTINGS, keep);
              saveSettings();
              renderSettings();
              applyUnits();
              emit('setting', { key: 'sensitivity', value: settings.sensitivity }); // 기기에도 민감도 전달
              emit('settingsReset'); // device-link.js: 보드의 식사 각도 기록 지움
              toast('설정을 처음 상태로 되돌렸어요');
            },
          },
        ],
      });
    },

    autoRecord() {
      updateSetting('autoRecord', !settings.autoRecord);
      toast(settings.autoRecord ? '스푼을 들면 자동으로 측정을 시작해요' : '식사 자동 기록을 껐어요');
    },

    unit() {
      choose({
        title: '떨림 세기 단위',
        desc: '앱 전체의 떨림 세기 표시 단위를 바꿔요.',
        value: settings.unit,
        options: [
          { value: 'g', label: '가속도 (g)', hint: '중력가속도 기준 · 예) 0.18 g' },
          { value: 'ms2', label: 'm/s²', hint: '1 g = 9.81 m/s² · 예) 1.77 m/s²' },
        ],
        onSelect: (v) => {
          updateSetting('unit', v);
          applyUnits();
          toast(`떨림 세기 단위를 ${unitName()}(으)로 바꿨어요`);
        },
      });
    },

    notify() {
      choose({
        title: '식사 알림',
        desc: '식사 시간에 측정을 잊지 않도록 알려드려요. (이 페이지가 열려 있을 때 동작)',
        value: settings.notify,
        options: [
          { value: 0, label: '끄기' },
          { value: 1, label: '하루 1회', hint: NOTIFY_TIMES[1].join(' · ') },
          { value: 2, label: '하루 2회', hint: NOTIFY_TIMES[2].join(' · ') },
          { value: 3, label: '하루 3회', hint: NOTIFY_TIMES[3].join(' · ') },
        ],
        onSelect: async (v) => {
          updateSetting('notify', v);
          if (v > 0 && 'Notification' in window && Notification.permission === 'default') {
            try {
              await Notification.requestPermission();
            } catch {
              /* 무시 */
            }
          }
          toast(v ? `${NOTIFY_LABEL[v]} 알림을 켰어요 (${NOTIFY_TIMES[v].join(', ')})` : '식사 알림을 껐어요');
        },
      });
    },

    export() {
      choose({
        title: '기록 내보내기',
        desc: '엑셀에서 열 수 있는 CSV 파일로 저장해요.',
        value: null,
        mode: 'action',
        options: [
          { value: 'history', label: '측정 기록', hint: `저장된 측정 ${history.length}건` },
          { value: 'weekly', label: '주간 리포트', hint: `${reportData.label} (리포트 화면에서 보고 있는 주)` },
        ],
        onSelect: (v) => (v === 'history' ? exportHistory() : exportWeekly()),
      });
    },

    privacy() {
      showOptionSheet({
        title: '개인정보 및 데이터',
        body: `
          <div class="info-box">
            측정 기록과 설정은 <b>이 기기의 브라우저에만</b> 저장돼요. 서버로 전송되지 않아요.
          </div>
          <div class="info-box">
            <div class="info-row"><span>저장된 측정 기록</span><b>${history.length}건</b></div>
            <div class="info-row"><span>저장 위치</span><b>브라우저 저장소</b></div>
          </div>`,
        actions: [
          {
            label: '설정 초기화',
            kind: 'soft',
            onClick() {
              confirmSheet('설정을 초기화할까요?', '프로필·단위·알림 설정이 처음 상태로 돌아가요.', '초기화', () => {
                Object.assign(settings, DEFAULT_SETTINGS);
                saveSettings();
                renderSettings();
                applyUnits();
                toast('설정을 초기화했어요');
              });
              return false;
            },
          },
          {
            label: '기록 모두 삭제',
            kind: 'danger',
            onClick() {
              confirmSheet('모든 측정 기록을 삭제할까요?', `저장된 ${history.length}건이 삭제되며 되돌릴 수 없어요.`, '삭제', () => {
                history = [];
                store.remove(HISTORY_KEY);
                renderHome();
                emit('historyCleared');
                toast('측정 기록을 모두 삭제했어요');
              });
              return false;
            },
          },
        ],
      });
    },

    help() {
      showOptionSheet({
        title: '도움말 및 문의',
        body: `
          <div class="faq">
            <details>
              <summary>측정은 어떻게 하나요?</summary>
              <p>식사 기록 탭에서 ‘측정 시작하기’를 누르고, 스푼을 평소처럼 잡은 채 식사하세요. 식사가 끝나면 ‘종료하기’를 누르면 기록이 저장돼요.</p>
            </details>
            <details>
              <summary>주파수와 세기는 무엇인가요?</summary>
              <p>주파수(Hz)는 1초에 손이 떨리는 횟수, 세기(g)는 떨림의 크기예요. 세기가 낮을수록 떨림이 잔잔하다는 뜻이에요.</p>
            </details>
            <details>
              <summary>스푼이 연결되지 않아요</summary>
              <p>스푼 전원과 블루투스가 켜져 있는지 확인한 뒤, 설정 → 기기 관리에서 ‘다시 연결’을 눌러 주세요.</p>
            </details>
          </div>`,
        actions: [
          { label: '닫기', kind: 'soft' },
          {
            label: '문의하기',
            onClick() {
              const body = `\n\n---\n앱 버전: 1.0.0\n기기: ${device.model} (펌웨어 ${device.firmware})`;
              location.href = `mailto:${CONFIG.SUPPORT_EMAIL}?subject=${encodeURIComponent('[온결 스푼] 문의')}&body=${encodeURIComponent(body)}`;
            },
          },
        ],
      });
    },
  };

  function confirmSheet(title, desc, okLabel, onOk) {
    showOptionSheet({
      title,
      desc,
      actions: [
        { label: '취소', kind: 'soft' },
        { label: okLabel, kind: 'danger', onClick: onOk },
      ],
    });
  }

  /* --- CSV 내보내기 --- */
  function downloadCsv(filename, rows) {
    const csv = rows
      .map((r) => r.map((v) => `"${String(v ?? '').replace(/"/g, '""')}"`).join(','))
      .join('\r\n');
    // 엑셀에서 한글이 깨지지 않도록 BOM 추가
    const blob = new Blob(['﻿' + csv], { type: 'text/csv;charset=utf-8' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  }

  const stamp = () => {
    const d = new Date();
    return `${d.getFullYear()}${String(d.getMonth() + 1).padStart(2, '0')}${String(d.getDate()).padStart(2, '0')}`;
  };

  function exportHistory() {
    if (!history.length) {
      toast('아직 저장된 측정 기록이 없어요');
      return;
    }
    const u = unitLabel();
    const rows = [['날짜', '시작 시각', '측정 시간', '평균 주파수(Hz)', `평균 세기(${u})`, '사용한 손', '민감도']];
    history.forEach((r) => {
      const d = new Date(r.startedAt);
      rows.push([
        `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`,
        `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`,
        formatTime(r.durationSec),
        r.avgFrequencyHz.toFixed(2),
        fmtAmp(r.avgIntensityG, 3),
        HAND_LABEL[r.hand] || '',
        SENS_LABEL[r.sensitivity] || '',
      ]);
    });
    // 파일 이름은 영문으로 (일부 환경에서 한글 파일명이 'download' 로 바뀌는 문제 방지)
    downloadCsv(`ongyeol-spoon_records_${stamp()}.csv`, rows);
    toast(`측정 기록 ${history.length}건을 내보냈어요`);
  }

  function exportWeekly() {
    // 리포트 화면에서 보고 있는 주를 내보냄
    const d = reportData;
    const u = unitLabel();
    const v = (x, f) => (x == null ? '-' : f(x));
    const ymd = (t) => `${t.getFullYear()}-${String(t.getMonth() + 1).padStart(2, '0')}-${String(t.getDate()).padStart(2, '0')}`;
    const rows = [
      ['주간 리포트', d.label],
      [],
      ['날짜', `평균 세기(${u})`, '식사 횟수', '구분'],
      ...d.days.map((x) => [ymd(x.date), v(x.g, fmtAmp), x.count, x.g == null ? '기록 없음' : x.real ? '측정' : '예시']),
      [],
      ['시간대', '시간', `평균 세기(${u})`],
      ...d.slots.map((s) => [s.meal, s.range, v(s.g, fmtAmp)]),
      [],
      [weekName(d.offset), v(d.avgG, fmtAmp)],
      ['식사 횟수', d.meals],
      ['평균 주파수(Hz)', v(d.avgFreq, (x) => x.toFixed(1))],
      ['한 끼 평균(분)', v(d.minutes, (x) => Math.round(x))],
    ];
    const s = d.start;
    downloadCsv(`ongyeol-spoon_weekly_${ymd(s).replace(/-/g, '')}.csv`, rows);
    toast(`${d.label} 리포트를 내보냈어요`);
  }

  /* --- 클릭 연결 --- */
  $$('[data-action]').forEach((el) => {
    const run = () => actions[el.dataset.action]?.();
    el.addEventListener('click', (e) => {
      e.stopPropagation();
      run();
    });
    if (el.getAttribute('role') === 'button') {
      el.addEventListener('keydown', (e) => {
        if (e.key === 'Enter' || e.key === ' ') {
          e.preventDefault();
          run();
        }
      });
    }
  });

  // 토글 버튼 자체를 눌러도 같은 동작
  $$('.toggle').forEach((tg) =>
    tg.addEventListener('click', (e) => {
      e.stopPropagation();
      actions[tg.dataset.setting]?.();
    })
  );

  /* --- 식사 알림 (페이지가 열려 있는 동안) --- */
  const notified = new Set();
  function checkMealReminder() {
    if (!settings.notify) return;
    const d = new Date();
    const hm = `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`;
    const key = `${d.toDateString()} ${hm}`;
    if (!NOTIFY_TIMES[settings.notify].includes(hm) || notified.has(key)) return;
    notified.add(key);
    const msg = '식사 시간이에요. 스푼으로 오늘의 떨림을 기록해 볼까요?';
    if ('Notification' in window && Notification.permission === 'granted') {
      try {
        new Notification('온결 스푼', { body: msg });
      } catch {
        toast(msg);
      }
    } else {
      toast(msg);
    }
    emit('reminder', { time: hm });
  }

  /* =========================================================
     스플래시 – 피그마 스마트 애니메이트 재현
     1) 0.1s 후 숟가락 Frame74 → Frame75 (0.6s ease-out)
     2) 1.8s 후 홈으로 (0.8s ease-out): 숟가락이 홈 카드 속 자리로 날아가 앉음
     ========================================================= */
  async function runSplash() {
    const splash = $('#splash');
    const bg = $('.splash-bg', splash);
    const holder = $('#splashSpoon');
    const a = $('.spoon-a', holder);
    const b = $('.spoon-b', holder);
    const target = $('#homeSpoon');

    const finish = () => {
      splash.classList.add('is-done');
      app.classList.remove('is-intro');
    };

    if (reduceMotion || !holder.animate) {
      await wait(600);
      finish();
      return;
    }

    const EASE_OUT = 'cubic-bezier(0, 0, 0.58, 1)';
    const t0 = performance.now();

    await wait(CONFIG.SPLASH_MORPH_DELAY);
    const morph = { duration: CONFIG.SPLASH_MORPH_MS, easing: EASE_OUT, fill: 'forwards' };
    a.animate(
      [
        { transform: 'rotate(0deg) scale(1)', opacity: 1 },
        { opacity: 0, offset: 0.55 },
        { transform: 'rotate(90deg) scale(1.5)', opacity: 0 },
      ],
      morph
    );
    await b.animate(
      [
        { transform: 'rotate(-90deg) scale(0.66)', opacity: 0 },
        { opacity: 1, offset: 0.45 },
        { transform: 'rotate(0deg) scale(1)', opacity: 1 },
      ],
      morph
    ).finished;

    await wait(Math.max(0, CONFIG.SPLASH_HOLD_MS - (performance.now() - t0)));

    // 프레임이 축소되어 있어도 정확히 겹치도록 화면 좌표를 앱 좌표로 변환
    const k = appScale();
    const from = holder.getBoundingClientRect();
    const to = target.getBoundingClientRect();
    const dx = (to.left + to.width / 2 - (from.left + from.width / 2)) / k;
    const dy = (to.top + to.height / 2 - (from.top + from.height / 2)) / k;
    const scale = to.width / a.getBoundingClientRect().width;
    const exit = { duration: CONFIG.SPLASH_EXIT_MS, easing: EASE_OUT, fill: 'forwards' };

    bg.animate([{ opacity: 1 }, { opacity: 0 }], exit);
    b.animate(
      [
        { transform: 'rotate(0deg) scale(1)', opacity: 1 },
        { opacity: 0, offset: 0.5 },
        { transform: 'rotate(-90deg) scale(0.66)', opacity: 0 },
      ],
      exit
    );
    a.animate(
      [
        { transform: 'rotate(90deg) scale(1.5)', opacity: 0 },
        { opacity: 1, offset: 0.5 },
        { transform: 'rotate(0deg) scale(1)', opacity: 1 },
      ],
      exit
    );
    await holder.animate(
      [
        { transform: 'translate(0px, 0px) scale(1)' },
        { transform: `translate(${dx}px, ${dy}px) scale(${scale})` },
      ],
      exit
    ).finished;

    finish();
  }

  /* =========================================================
     기기 연동용 API
     ---------------------------------------------------------
     기기(블루투스 / 시리얼 / 서버)에서 값을 받으면 아래처럼 호출하세요.

       Spoon.setLive(4.3, 0.17);                 // 실시간 주파수(Hz), 세기(g) – 항상 g 로 넣으세요
       Spoon.setDevice({ connected: true, battery: 82, model: 'Gimbal 225496156', firmware: '1.2.0' });
       Spoon.on('end', (result) => { ... });     // 측정 종료 시 결과 받기
       Spoon.on('setting', ({key, value}) => { ... }); // 설정 변경 (사용하는 손 등) 을 기기로 전달
       Spoon.start(); Spoon.pause(); Spoon.stop();

     예) WebSocket 서버에서 JSON {"freq":4.3,"g":0.17} 을 보내는 경우
       const ws = new WebSocket('ws://192.168.0.10:8080');
       ws.onmessage = (e) => { const d = JSON.parse(e.data); Spoon.setLive(d.freq, d.g); };
     ========================================================= */
  const listeners = {};
  function emit(type, payload) {
    (listeners[type] || []).forEach((fn) => {
      try {
        fn(payload);
      } catch (err) {
        console.error(err);
      }
    });
  }

  function setDevice(patch = {}) {
    if (patch.name) patch.alias = patch.name; // 이전 버전 호환
    Object.assign(device, patch);
    renderDevice();
  }

  window.Spoon = {
    setLive,
    setDevice,
    start: () => measureState === 'idle' && startMeasurement(),
    pause: () => measureState !== 'idle' && togglePause(),
    stop: () => measureState !== 'idle' && stopMeasurement(),
    show: showScreen,
    renderReport,
    on(type, fn) {
      (listeners[type] = listeners[type] || []).push(fn); // 구형 휴대폰 브라우저 호환
    },
    get state() {
      return measureState;
    },
    get elapsedSeconds() {
      return Timer.seconds;
    },
    get history() {
      return history.slice();
    },
    settings,
    device,
    config: CONFIG,
    // device-link.js 가 설정 시트(식사 각도)를 같은 디자인으로 띄울 때 사용
    ui: { showOptionSheet, closeSheet: () => closeSheet(optLayer), toast },
  };

  /* =========================================================
     시작
     ========================================================= */
  app.classList.add('is-intro');

  // 스플래시가 어떤 이유로든 멈추지 않도록: 오류가 나거나 4초가 지나면 바로 홈으로
  const forceHome = () => {
    $('#splash').classList.add('is-done');
    app.classList.remove('is-intro');
  };
  const safety = setTimeout(forceHome, 4000);

  try {
    fitFrame();
    startClock();
    startBattery();
    renderSettings();
    renderDevice();
    $$('.amp-unit').forEach((el) => (el.textContent = unitLabel()));
    renderHome();
    renderLive();
    renderReport();
    Wave.build();
    setInterval(checkMealReminder, 20000);
  } catch (err) {
    console.error('[초기화 오류]', err);
  }

  runSplash()
    .catch((err) => {
      console.error('[스플래시 오류]', err);
      forceHome();
    })
    .finally(() => clearTimeout(safety));
})();
