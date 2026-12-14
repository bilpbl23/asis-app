# ASIS - Asisten Pribadi Berbasis Perintah (Web, ditulis dengan C)

Satu kolom perintah teks untuk mencatat **tugas**, **pengeluaran**, dan **pengingat**.
Server web dan parser perintah ditulis murni dengan C (tanpa library tambahan).

## Cara menjalankan (Windows)
1. Pastikan ada compiler `gcc` (MinGW-w64 / MSYS2 / Dev-C++ / Code::Blocks).
2. Klik dua kali **build.bat** (compile, jalankan server, dan buka browser otomatis).
   Manual: `gcc main.c -o asis.exe -lws2_32` lalu jalankan `asis.exe`, buka http://localhost:8080
3. Port bentrok? Jalankan `asis.exe 9000` lalu buka http://localhost:9000

Dev-C++: buat project dari main.c, di *Project Options > Parameters > Linker* tambahkan `-lws2_32`.
Pastikan `asis.exe` dijalankan dari folder ini (harus sejajar dengan folder `public`).
Linux/Mac: `gcc main.c -o asis && ./asis`

Secara bawaan Asis hanya bisa dibuka dari komputer ini. Untuk membukanya dari HP di Wi-Fi yang sama,
jalankan `asis.exe lan` (atau `./asis lan`). Hati-hati: tidak ada login, jadi siapa pun di Wi-Fi itu bisa membuka datanya.

## Perintah
| Ketik | Hasil |
|---|---|
| `tugas laporan UAS deadline besok prioritas tinggi` | tambah tugas |
| `tugas belajar C deadline 20 des` | tanggal: besok, lusa, 3 hari lagi, jumat, 20 des, 20/12, 20 desember 2026 |
| `catat makan siang 25rb` | nominal: 25rb, 25k, 25.000, 1,5jt, Rp25000, 25 rb |
| `catat bensin 50.000 kemarin` | boleh disertai tanggal |
| `ingatkan meeting jumat 09.00` | jam: 09.00, 9:30, jam 9, jam 7 malam, 2 jam lagi |
| `ubah tugas 1 deadline lusa` / `ubah catat 2 30rb` / `ubah ingat 1 jam 10` | ubah data; yang tidak disebut tetap |
| `cari makan` | cari di tugas, pengeluaran, dan pengingat |
| `rekap` | ringkasan: tugas mendesak, pengeluaran, pengingat berikutnya |
| `selesai 3` | tandai tugas #3 selesai (ulang = buka lagi); `selesai #3` juga bisa |
| `hapus tugas 3` / `hapus catat 2` / `hapus ingat 1` | hapus item |
| `batal` | urungkan hapus terakhir (ada juga tombol **Urungkan**) |
| `bantuan` | daftar perintah |

Di layar: klik kotak untuk menyelesaikan tugas, tombol pensil untuk ubah, tombol x untuk hapus (dengan konfirmasi), dropdown untuk mengurutkan
tugas, panah atas/bawah di kolom perintah untuk riwayat, `/` untuk fokus ke kolom perintah.

Pengingat berbunyi saat waktunya selama halaman Asis terbuka. Klik ikon **lonceng** untuk mengatur bunyi, volume,
waktu pengingat, dan notifikasi browser (ada tombol tes). Setelah refresh, klik halaman sekali supaya suara diizinkan browser.

## Struktur proyek
```
main.c            seluruh logika C (server, parser, sorting, file)
public/           index.html, style.css, app.js  (UI/UX)
data/             tugas.txt, pengeluaran.txt, pengingat.txt (dibuat otomatis)
build.bat         compile + jalankan
```

## Alur kerja (untuk dijelaskan ke dosen)
1. Browser mengirim teks perintah ke server (`POST /api/cmd`).
2. `tokenize()` memecah kalimat jadi kata. `extract_date / extract_time / extract_priority / extract_money`
   mengambil bagian yang dikenali dan menandainya. Sisa kata = judul/keterangan.
3. Data masuk ke **array of struct** (`Tugas`, `Pengeluaran`, `Pengingat`) lalu disimpan ke file (`save_all`).
4. Browser meminta `GET /api/data`. Server mengurutkan data, lalu mengirim JSON.
5. `app.js` menggambar kartu-kartu di halaman.

## Konsep C yang dipakai
- **struct + array of struct** : tiga tipe data, kapasitas statis `MAX_ITEM`
- **String handling** : `strtok`, `sscanf`, `strchr`, `strstr`, `snprintf`, `tolower`, parsing manual angka/uang/tanggal
- **Sorting manual** : `insertion_sort()` generik (bisa untuk semua struct, memakai `memcpy` dan `size`)
  dengan **function pointer** `Comparator`. Urutan tugas bisa diganti (deadline / prioritas / nama)
  hanya dengan mengganti pembanding di `sort_tugas_by()`.
- **Pointer + memori dinamis** : `malloc/realloc/free` pada `Buf` (buffer JSON yang tumbuh sendiri)
- **File I/O** : `fopen/fgets/fprintf`, format `id|judul|...` per baris
- **Socket / HTTP server** : `socket, bind, listen, accept, recv, send, select` (Winsock di Windows)
- **Waktu** : `time, localtime, mktime, difftime` untuk tanggal relatif ("besok", "jumat", "3 hari lagi")

## Skrip demo (60 detik)
1. Buka halaman: tampilan kosong yang ramah, ada contoh perintah.
2. Ketik: `tugas laporan UAS deadline besok prioritas tinggi`, `tugas belajar C deadline 20 des`,
   `catat makan siang 25rb`, `ingatkan meeting jumat 09.00`.
3. Ubah dropdown urutan (Deadline -> Prioritas) dan tunjukkan daftar berubah.
4. Ketik `rekap`. Centang satu tugas.
5. Tutup server, jalankan lagi: data masih ada (tersimpan di file).

## Kemungkinan pertanyaan dosen
- **Ini AI?** Bukan. Parser berbasis aturan (kata kunci dan pola). Sengaja ringan dan cepat; bisa dikembangkan ke NLP.
- **Kenapa insertion sort?** Datanya kecil (maks 200), sederhana, dan *stabil* (urutan item sama tidak tertukar).
  Kompleksitas O(n^2), cukup untuk skala ini; bisa diganti quick sort cukup dengan mengganti fungsi sort-nya.
- **Perintah salah?** Ditolak dengan pesan yang menjelaskan format yang benar.
- **Kenapa C?** Ringan, tanpa dependensi, struktur data dan memori dikendalikan langsung.
- **Keamanan?** Teks user dibersihkan (`copy_clean`), halaman memakai `textContent` (anti XSS),
  path file divalidasi (anti path traversal), panjang perintah dibatasi.

## Batasan jujur (sebut sebagai rencana pengembangan)
- Satu pengguna, belum ada login. Server memproses satu koneksi dalam satu waktu.
- Kapasitas tetap 200 item per modul. Perintah harus mengikuti pola yang dikenali.
- Pengembangan: login multi-user, notifikasi saat halaman tertutup, database, ekspor CSV, lebih banyak modul.
