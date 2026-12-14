/* ASIS - logika tampilan. Semua data berasal dari server C lewat /api/data. */
(function () {
  "use strict";

  var $ = function (s) { return document.querySelector(s); };
  var state = null;
  var sortKey = "deadline";
  var seen = { tugas: null, pengeluaran: null, pengingat: null };   // untuk animasi item baru
  var history = [], histPos = 0;

  var BULAN = ["Jan", "Feb", "Mar", "Apr", "Mei", "Jun", "Jul", "Agu", "Sep", "Okt", "Nov", "Des"];
  var PRIO = ["", "Rendah", "Sedang", "Tinggi"];

  /* ---------- helper ---------- */
  function store(k, v) { try { if (v === undefined) return localStorage.getItem(k); localStorage.setItem(k, v); } catch (e) { return null; } }

  function el(tag, cls, text) {
    var n = document.createElement(tag);
    if (cls) n.className = cls;
    if (text !== undefined) n.textContent = text;          // textContent = aman dari XSS
    return n;
  }

  function rp(n) { return "Rp" + String(n).replace(/\B(?=(\d{3})+(?!\d))/g, "."); }

  function tglPendek(iso) {
    var p = iso.split("-");
    return parseInt(p[2], 10) + " " + BULAN[parseInt(p[1], 10) - 1];
  }

  function relatif(sisa) {
    if (sisa === null) return "Tanpa deadline";
    if (sisa < 0) return "Terlambat " + (-sisa) + " hari";
    if (sisa === 0) return "Hari ini";
    if (sisa === 1) return "Besok";
    return sisa + " hari lagi";
  }

  function svgCheck() {
    var s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    s.setAttribute("viewBox", "0 0 16 16");
    var p = document.createElementNS("http://www.w3.org/2000/svg", "path");
    p.setAttribute("d", "M3 8.5l3.2 3.2L13 4.8");
    p.setAttribute("fill", "none"); p.setAttribute("stroke", "currentColor");
    p.setAttribute("stroke-width", "2.4"); p.setAttribute("stroke-linecap", "round"); p.setAttribute("stroke-linejoin", "round");
    s.appendChild(p);
    return s;
  }

  /* ---------- komunikasi dengan server C ---------- */
  function api(path, opts) {
    return fetch(path, opts).then(function (r) { return r.json(); });
  }

  function load() {
    return api("/api/data?sort=" + encodeURIComponent(sortKey)).then(function (d) {
      state = d;
      render();
    }).catch(function () {
      showReply({ ok: false, pesan: "Server Asis tidak merespons. Pastikan asis.exe masih berjalan." });
    });
  }

  function kirim(text) {
    var btn = $("#send");
    btn.disabled = true;
    return api("/api/cmd", { method: "POST", headers: { "Content-Type": "text/plain;charset=utf-8" }, body: text })
      .then(function (j) { showReply(j); return load(); })
      .catch(function () { showReply({ ok: false, pesan: "Server Asis tidak merespons. Pastikan asis.exe masih berjalan." }); })
      .then(function () { btn.disabled = false; $("#cmd").focus(); });
  }

  function aksi(path) {
    return api(path, { method: "POST" }).then(function (j) { showReply(j); return load(); })
      .catch(function () { showReply({ ok: false, pesan: "Server Asis tidak merespons. Pastikan server masih berjalan." }); });
  }

  /* ---------- balasan Asis ---------- */
  var timerBalasan = null;
  function showReply(j) {
    var box = $("#reply");
    box.hidden = false;
    box.classList.toggle("err", !j.ok);
    $("#reply-icon").textContent = j.ok ? "✓" : "!";
    $("#reply-text").textContent = j.pesan;
    // pesan sukses satu baris hilang sendiri; error, pengingat, rekap/cari/bantuan tetap tampil
    var habisHapus = j.ok && /" dihapus\.$/.test(j.pesan);
    $("#urungkan").hidden = !habisHapus;
    clearTimeout(timerBalasan);
    if (j.ok && j.pesan.indexOf("\n") < 0 && j.pesan.indexOf("⏰") !== 0) timerBalasan = setTimeout(function () { box.hidden = true; }, habisHapus ? 10000 : 5000);
  }

  /* ---------- render ---------- */
  function markFresh(kind, items) {
    var ids = items.map(function (i) { return i.id; });
    var fresh = {};
    if (seen[kind] !== null) ids.forEach(function (id) { if (seen[kind].indexOf(id) < 0) fresh[id] = true; });
    seen[kind] = ids;
    return fresh;
  }

  function emptyState(title, hint, example) {
    var d = el("li", "empty");
    d.appendChild(el("b", null, title));
    d.appendChild(document.createTextNode(hint));
    d.appendChild(document.createElement("br"));
    d.appendChild(el("code", null, example));
    return d;
  }

  function delBtn(jenis, id, label) {
    var b = el("button", "del", "×");
    b.type = "button";
    b.setAttribute("aria-label", "Hapus " + label);
    b.addEventListener("click", function () {
      if (window.confirm("Hapus " + label + "?")) aksi("/api/hapus?jenis=" + jenis + "&id=" + id);
    });
    return b;
  }

  function editBtn(jenis, id, label) {            // mengisi kolom perintah: "ubah tugas 3 "
    var b = el("button", "edit", "✎");
    b.type = "button";
    b.title = "Ubah";
    b.setAttribute("aria-label", "Ubah " + label);
    b.addEventListener("click", function () {
      var input = $("#cmd");
      input.value = "ubah " + jenis + " " + id + " ";
      input.focus();
    });
    return b;
  }

  function tombolAksi(jenis, id, label) {
    var d = el("div", "item-actions");
    d.appendChild(editBtn(jenis, id, label));
    d.appendChild(delBtn(jenis, id, label));
    return d;
  }

  function renderTugas() {
    var ul = $("#list-tugas"), fresh = markFresh("tugas", state.tugas);
    ul.textContent = "";
    if (!state.tugas.length) ul.appendChild(emptyState("Belum ada tugas", "Tambahkan lewat kolom perintah di bawah.", "tugas laporan UAS deadline besok"));
    state.tugas.forEach(function (t) {
      var li = el("li", "item tugas-" + t.prioritas + (t.selesai ? " done" : "") + (fresh[t.id] ? " fresh" : ""));

      var chk = el("button", "check");
      chk.type = "button";
      chk.setAttribute("aria-label", (t.selesai ? "Buka kembali tugas " : "Tandai selesai: ") + t.judul);
      chk.setAttribute("aria-pressed", t.selesai ? "true" : "false");
      chk.appendChild(svgCheck());
      chk.addEventListener("click", function () { aksi("/api/selesai?id=" + t.id); });

      var body = el("div");
      body.appendChild(el("div", "item-title", t.judul));
      var meta = el("div", "item-meta");
      meta.appendChild(el("span", "id", "#" + t.id));
      if (!t.selesai) {
        var cls = "badge plain";
        if (t.sisa !== null && t.sisa < 0) cls = "badge late";
        else if (t.sisa !== null && t.sisa <= 1) cls = "badge soon";
        var txt = relatif(t.sisa) + (t.deadline ? " · " + tglPendek(t.deadline) : "");
        meta.appendChild(el("span", cls, txt));
        meta.appendChild(el("span", "badge p" + t.prioritas, PRIO[t.prioritas]));
      } else {
        meta.appendChild(el("span", "badge plain", "Selesai"));
      }
      body.appendChild(meta);

      li.appendChild(chk); li.appendChild(body); li.appendChild(tombolAksi("tugas", t.id, "tugas " + t.judul));
      ul.appendChild(li);
    });
  }

  function renderPengingat() {
    var ul = $("#list-pengingat"), fresh = markFresh("pengingat", state.pengingat);
    ul.textContent = "";
    if (!state.pengingat.length) ul.appendChild(emptyState("Belum ada pengingat", "Asis akan mengurutkannya dari yang terdekat.", "ingatkan meeting jumat 09.00"));
    state.pengingat.forEach(function (p) {
      var li = el("li", "item" + (p.lewat ? " past" : "") + (fresh[p.id] ? " fresh" : ""));
      var box = el("div", "time-box", p.jam);
      box.appendChild(el("small", null, tglPendek(p.tanggal)));
      var body = el("div");
      body.appendChild(el("div", "item-title", p.acara));
      var meta = el("div", "item-meta");
      meta.appendChild(el("span", "id", "#" + p.id));
      meta.appendChild(el("span", p.lewat ? "badge plain" : "badge plain", p.lewat ? "Sudah lewat" : relatif(p.sisa)));
      body.appendChild(meta);
      li.appendChild(box); li.appendChild(body); li.appendChild(tombolAksi("ingat", p.id, "pengingat " + p.acara));
      ul.appendChild(li);
    });
  }

  function renderPengeluaran() {
    var ul = $("#list-pengeluaran"), fresh = markFresh("pengeluaran", state.pengeluaran);
    ul.textContent = "";
    $("#total-keluar").textContent = state.pengeluaran.length ? "Bulan ini " + rp(state.rekap.bulan) : "";
    if (!state.pengeluaran.length) ul.appendChild(emptyState("Belum ada pengeluaran", "Cukup sebut keterangan dan nominalnya.", "catat makan siang 25rb"));
    state.pengeluaran.forEach(function (k) {
      var li = el("li", "item" + (fresh[k.id] ? " fresh" : ""));
      li.style.gridTemplateColumns = "1fr auto";
      var body = el("div");
      body.appendChild(el("div", "item-title", k.ket));
      var meta = el("div", "item-meta");
      meta.appendChild(el("span", "id", "#" + k.id));
      meta.appendChild(el("span", null, k.tanggal === state.hari_ini ? "Hari ini" : tglPendek(k.tanggal)));
      body.appendChild(meta);
      var right = el("div", "amount-box");
      right.appendChild(el("span", "amount", rp(k.nominal)));
      right.appendChild(tombolAksi("catat", k.id, "catatan " + k.ket));
      li.appendChild(body); li.appendChild(right);
      ul.appendChild(li);
    });
  }

  function render() {
    var r = state.rekap;
    $("#s-aktif").textContent = r.aktif;
    $("#s-aktif-sub").textContent = r.selesai ? r.selesai + " selesai" : "";
    $("#s-mendesak").textContent = r.mendesak;
    var sm = $("#stat-mendesak");
    sm.classList.toggle("late", r.terlambat > 0);
    sm.classList.toggle("hot", r.terlambat === 0 && r.mendesak > 0);
    $("#s-hari").textContent = rp(r.hari);
    $("#s-bulan").textContent = rp(r.bulan);
    $("#nav-tugas").textContent = state.tugas.length;
    $("#nav-pengingat").textContent = state.pengingat.length;
    $("#nav-pengeluaran").textContent = state.pengeluaran.length;
    renderTugas(); renderPengingat(); renderPengeluaran();
    renderGrafik(); renderSorot();
    $("#mulai").hidden = state.tugas.length + state.pengingat.length + state.pengeluaran.length > 0;
    cekPengingat();
  }

  /* ---------- pengingat berbunyi + notifikasi ----------
   * Berjalan selama halaman Asis terbuka. Waktu dibandingkan dengan jam komputer. */
  var audio = null;
  var sudahBunyi = [];
  try { sudahBunyi = JSON.parse(store("asis-bunyi") || "[]"); } catch (e) { sudahBunyi = []; }

  function siapkanSuara() {                       // browser hanya mengizinkan suara setelah ada klik/ketik
    try {
      audio = audio || new (window.AudioContext || window.webkitAudioContext)();
      if (audio.state === "suspended") audio.resume();
    } catch (e) { audio = null; }
  }

  /* ---------- pengaturan notifikasi (disimpan di browser) ---------- */
  var setel = { suara: true, volume: 50, awal: 0, browser: true };
  try {
    var tersimpan = JSON.parse(store("asis-setel") || "{}");
    Object.keys(setel).forEach(function (k) { if (typeof tersimpan[k] === typeof setel[k]) setel[k] = tersimpan[k]; });
  } catch (e) { /* pakai bawaan */ }

  function bunyi() {                              // tiga "bip" tanpa file suara
    if (!audio || !setel.suara || !setel.volume) return;
    [0, 0.35, 0.7].forEach(function (mulai) {
      var osc = audio.createOscillator(), vol = audio.createGain(), t = audio.currentTime + mulai;
      osc.frequency.value = 880;
      vol.gain.setValueAtTime(0.5 * setel.volume / 100, t);
      vol.gain.exponentialRampToValueAtTime(0.001, t + 0.25);
      osc.connect(vol); vol.connect(audio.destination);
      osc.start(t); osc.stop(t + 0.26);
    });
  }

  function umumkan(judul, isi) {                  // pesan di layar + bunyi + notifikasi browser
    showReply({ ok: true, pesan: "⏰ " + judul + ": " + isi });
    bunyi();
    try {
      if (setel.browser && window.Notification && Notification.permission === "granted")
        new Notification("Pengingat Asis", { body: isi, icon: "apple-touch-icon.png" });
    } catch (e) { /* sebagian browser tidak mendukung; bunyi dan pesan tetap muncul */ }
  }

  function cekPengingat() {
    if (!state) return;
    var sekarang = Date.now(), jatuh = [], segera = [];
    state.pengingat.forEach(function (p) {
      var waktu = new Date(p.tanggal + "T" + p.jam + ":00").getTime();
      var kunci = [p.id, p.tanggal, p.jam, p.acara].join("|");
      if (sekarang >= waktu) {
        if (sekarang - waktu < 5 * 60000 && sudahBunyi.indexOf(kunci) < 0) { sudahBunyi.push(kunci); jatuh.push(p.acara + " (" + p.jam + ")"); }
      } else if (setel.awal && waktu - sekarang <= setel.awal * 60000 && sudahBunyi.indexOf("awal|" + kunci) < 0) {
        sudahBunyi.push("awal|" + kunci);
        segera.push(p.acara + " (" + p.jam + ")");
      }
    });
    if (!jatuh.length && !segera.length) return;
    store("asis-bunyi", JSON.stringify(sudahBunyi.slice(-400)));
    if (jatuh.length) umumkan("Waktunya", jatuh.concat(segera).join(", "));
    else umumkan("Sebentar lagi", segera.join(", "));
  }

  function tampilkanSetel() {
    var izin = window.Notification ? Notification.permission : "tidak-ada";
    $("#set-suara").checked = setel.suara;
    $("#set-volume").value = setel.volume;
    $("#set-volume").disabled = !setel.suara;
    $("#set-awal").value = String(setel.awal);
    $("#set-browser").checked = setel.browser && izin === "granted";
    $("#set-browser").disabled = izin === "denied" || izin === "tidak-ada";
    $("#izin-teks").textContent =
      izin === "granted" ? "Izin browser: diberikan." :
      izin === "denied" ? "Diblokir browser. Di Safari: Settings → Websites → Notifications, lalu pilih Allow untuk alamat ini." :
      izin === "tidak-ada" ? "Browser ini tidak mendukung notifikasi." : "Centang untuk memberi izin.";
    $("#notif").classList.toggle("aktif", setel.suara || (setel.browser && izin === "granted"));
  }

  function simpanSetel() { store("asis-setel", JSON.stringify(setel)); tampilkanSetel(); }

  function bukaSetel(buka) {
    $("#setel").hidden = !buka;
    $("#notif").setAttribute("aria-expanded", buka ? "true" : "false");
    if (buka) tampilkanSetel();
  }

  function pasangSetel() {
    $("#notif").addEventListener("click", function () { bukaSetel($("#setel").hidden); });
    $("#set-suara").addEventListener("change", function (e) { setel.suara = e.target.checked; simpanSetel(); });
    $("#set-volume").addEventListener("change", function (e) { setel.volume = Number(e.target.value); simpanSetel(); siapkanSuara(); bunyi(); });
    $("#set-awal").addEventListener("change", function (e) { setel.awal = Number(e.target.value); simpanSetel(); cekPengingat(); });
    $("#set-browser").addEventListener("change", function (e) {
      setel.browser = e.target.checked; simpanSetel();
      if (setel.browser && window.Notification && Notification.permission === "default") {
        var p = Notification.requestPermission(tampilkanSetel);
        if (p && p.then) p.then(tampilkanSetel);
      }
    });
    $("#set-tes").addEventListener("click", function () { siapkanSuara(); umumkan("Tes", "beginilah bunyi pengingatmu"); });
    document.addEventListener("click", function (e) {            // klik di luar panel = tutup
      if (!$("#setel").hidden && !$("#setel").contains(e.target) && !$("#notif").contains(e.target)) bukaSetel(false);
    });
    document.addEventListener("keydown", function (e) { if (e.key === "Escape") bukaSetel(false); });
    tampilkanSetel();
  }

  /* ---------- grafik pengeluaran 7 hari ---------- */
  var HARI = ["Min", "Sen", "Sel", "Rab", "Kam", "Jum", "Sab"];

  function isoLokal(d) {
    return d.getFullYear() + "-" + ("0" + (d.getMonth() + 1)).slice(-2) + "-" + ("0" + d.getDate()).slice(-2);
  }

  function renderGrafik() {
    var box = $("#grafik"), hari = [], total = 0, maks = 0;
    var dasar = new Date(state.hari_ini + "T12:00:00");
    for (var i = 6; i >= 0; i--) {
      var d = new Date(dasar); d.setDate(d.getDate() - i);
      var iso = isoLokal(d), jumlah = 0;
      state.pengeluaran.forEach(function (k) { if (k.tanggal === iso) jumlah += k.nominal; });
      hari.push({ iso: iso, nama: HARI[d.getDay()], jumlah: jumlah });
      total += jumlah; maks = Math.max(maks, jumlah);
    }
    box.textContent = "";
    hari.forEach(function (h) {
      var kol = el("div", "bar-col" + (h.iso === state.hari_ini ? " today" : ""));
      var area = el("div", "bar-area");
      var bar = el("div", "bar");
      bar.style.height = (maks ? Math.max(6, Math.round(h.jumlah / maks * 100)) : 6) + "%";
      if (h.jumlah) bar.appendChild(el("span", "bar-val", rp(h.jumlah)));
      area.appendChild(bar);
      kol.title = tglPendek(h.iso) + ": " + rp(h.jumlah);
      kol.appendChild(area); kol.appendChild(el("small", null, h.nama));
      box.appendChild(kol);
    });
    $("#grafik-total").textContent = rp(total);
    $("#panel-grafik").classList.toggle("kosong", total === 0);
  }

  /* ---------- panel samping ---------- */
  function renderSorot() {
    var berikut = state.pengingat.filter(function (p) { return !p.lewat; })[0];
    $("#next-jam").textContent = berikut ? berikut.jam : "--:--";
    $("#next-acara").textContent = berikut ? berikut.acara : "Belum ada pengingat";
    $("#next-kapan").textContent = berikut ? relatif(berikut.sisa) + " · " + tglPendek(berikut.tanggal) : "";

    var top = null;                                             // cari deadline terdekat (belum selesai)
    state.tugas.forEach(function (t) {
      if (t.selesai) return;
      var a = t.deadline || "9999", b = top ? top.deadline || "9999" : "";
      if (!top || a < b || (a === b && t.prioritas > top.prioritas)) top = t;
    });
    $("#top-judul").textContent = top ? top.judul : "Tidak ada tugas";
    $("#top-kapan").textContent = top ? relatif(top.sisa) + " · prioritas " + PRIO[top.prioritas].toLowerCase() : "Santai dulu.";
    $("#s-selesai").textContent = state.rekap.selesai;
  }

  /* ---------- sapaan ---------- */
  function sapaan() {
    var d = new Date(), h = d.getHours();
    var s = h < 11 ? "Selamat pagi" : h < 15 ? "Selamat siang" : h < 18 ? "Selamat sore" : "Selamat malam";
    $("#sapaan").textContent = s + ". Ada yang bisa Asis bantu?";
    try { $("#tanggal").textContent = d.toLocaleDateString("id-ID", { weekday: "long", day: "numeric", month: "long", year: "numeric" }); }
    catch (e) { $("#tanggal").textContent = d.toDateString(); }
  }

  /* ---------- tema ---------- */
  function setTheme(t) {
    document.documentElement.setAttribute("data-theme", t);
    $("#theme-name").textContent = t === "dark" ? "gelap" : "terang";
    store("asis-theme", t);
  }

  /* Ganti tema dengan lingkaran yang melebar dari tombol (View Transitions API).
   * Browser lama: warna memudar halus. "Kurangi gerakan" aktif: langsung ganti. */
  function gantiTema() {
    var akar = document.documentElement;
    var baru = akar.getAttribute("data-theme") === "dark" ? "light" : "dark";
    if (window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches) { setTheme(baru); return; }
    if (!document.startViewTransition) {
      akar.classList.add("ganti-tema");
      setTheme(baru);
      setTimeout(function () { akar.classList.remove("ganti-tema"); }, 500);
      return;
    }
    var k = $("#theme").getBoundingClientRect();
    var x = k.left + k.width / 2, y = k.top + k.height / 2;
    var jari = Math.hypot(Math.max(x, window.innerWidth - x), Math.max(y, window.innerHeight - y));
    document.startViewTransition(function () { setTheme(baru); }).ready.then(function () {
      akar.animate(
        { clipPath: ["circle(0px at " + x + "px " + y + "px)", "circle(" + jari + "px at " + x + "px " + y + "px)"] },
        { duration: 600, easing: "ease-in-out", pseudoElement: "::view-transition-new(root)" });
    }).catch(function () { /* animasi dilewati browser; tema tetap berganti */ });
  }

  /* ---------- event ---------- */
  function init() {
    var saved = store("asis-theme");
    var dark = window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches;
    setTheme(saved || (dark ? "dark" : "light"));
    $("#theme").addEventListener("click", gantiTema);

    document.querySelectorAll(".nav-btn").forEach(function (b) {
      b.addEventListener("click", function () {
        document.querySelectorAll(".nav-btn").forEach(function (x) { x.classList.remove("active"); });
        b.classList.add("active");
        document.body.setAttribute("data-filter", b.getAttribute("data-filter"));
      });
    });

    $("#sort").addEventListener("change", function (e) { sortKey = e.target.value; load(); });

    var input = $("#cmd");
    $("#cmdform").addEventListener("submit", function (e) {
      e.preventDefault();
      var text = input.value.trim();
      if (!text) return;
      history.push(text); histPos = history.length;
      input.value = "";
      kirim(text);
    });

    input.addEventListener("keydown", function (e) {            // panah atas/bawah = riwayat perintah
      if (e.key === "ArrowUp" && history.length) { histPos = Math.max(0, histPos - 1); input.value = history[histPos]; e.preventDefault(); }
      else if (e.key === "ArrowDown" && history.length) { histPos = Math.min(history.length, histPos + 1); input.value = history[histPos] || ""; e.preventDefault(); }
    });

    document.addEventListener("click", siapkanSuara);
    document.addEventListener("keydown", siapkanSuara);
    pasangSetel();
    setInterval(cekPengingat, 5000);

    document.querySelectorAll("[data-cmd]").forEach(function (c) {
      c.addEventListener("click", function () {
        var cmd = c.getAttribute("data-cmd");
        if (c.getAttribute("data-send")) { kirim(cmd); return; }
        input.value = cmd; input.focus();
      });
    });

    $("#reply-x").addEventListener("click", function () { $("#reply").hidden = true; });
    $("#urungkan").addEventListener("click", function () { kirim("batal"); });

    document.addEventListener("keydown", function (e) {
      var tag = (document.activeElement && document.activeElement.tagName) || "";
      if (e.key === "/" && tag !== "INPUT" && tag !== "SELECT") { e.preventDefault(); input.focus(); }
    });

    sapaan();
    setInterval(sapaan, 60000);                                 // pagi -> siang tanpa refresh
    load();
    setInterval(load, 30000);                                   // segarkan otomatis tiap 30 detik
  }

  init();
})();
