# Penjelasan ASIS (bahan belajar UAS)

Alur singkat: **browser kirim teks → server terima → parser pahami → simpan ke array dan file → browser minta data → server urutkan dan kirim → halaman digambar.**

Nomor baris mengacu ke `main.c` versi sekarang.

## 1. Server (`main` baris 1487, `handle_client` baris 1401)

Anggap server seperti loket.

1. `socket()` membuat loketnya.
2. `bind()` memberi nomor loket (port 8080).
3. `listen()` membuka loket.
4. `accept()` menerima satu tamu (browser). Ini ada di dalam `for (;;)`, jadi loket tidak pernah tutup.
5. `handle_client()` membaca permintaan dengan `recv()`, lalu membalas dengan `send()`.
6. Koneksi ditutup, lalu menunggu tamu berikutnya.

Permintaan yang dilayani:

| Permintaan | Gunanya |
|---|---|
| `GET /` dan file lain | kirim HTML/CSS/JS dari folder `public/` |
| `GET /api/data?sort=...` | kirim semua data dalam bentuk JSON |
| `POST /api/cmd` | jalankan perintah teks |
| `POST /api/selesai`, `/api/hapus` | tombol centang dan tombol x |

Di Windows, socket memakai **Winsock**, sehingga perlu `WSAStartup` dan `-lws2_32`. Bagian `#ifdef _WIN32` membuat kode yang sama juga bisa jalan di Linux/Mac.

## 2. Parser (`tokenize` baris 467, `handle_command` baris 1189)

1. `tokenize()` memotong kalimat per kata memakai `strtok`.
2. Kata pertama menentukan jenis perintah: `tugas`, `catat`, `ingatkan`, dan seterusnya.
3. Fungsi `extract_...` mencari bagian yang dikenali, lalu menandainya di array `used[]`.
4. Kata yang **tidak** ditandai digabung menjadi judul atau keterangan. Tugas dengan judul dan deadline sama yang belum selesai ditolak.

Contoh: `tugas laporan UAS deadline besok prioritas tinggi`

| Kata | Diambil oleh |
|---|---|
| `tugas` | jenis perintah |
| `deadline besok` | `extract_date` (baris 581) |
| `prioritas tinggi` | `extract_priority` (baris 652) |
| `laporan UAS` | sisanya, jadi judul |

- **Tanggal** (`parse_date_at`, baris 521): kata relatif (besok, lusa, jumat) dihitung dari hari ini dengan `mktime`. Format `16/12` dan `16 des` diperiksa oleh `valid_date`, termasuk tahun kabisat. Untuk tugas dan pengingat tanggalnya maju ke depan. Untuk pengeluaran mundur ke belakang.
- **Jam** (`extract_time`, baris 631): `09.00`, `jam 9`, `jam 7 malam`, `2 jam lagi`, `30 menit lagi`. Waktu yang sudah lewat ditolak.
- **Nominal** (`extract_money`, baris 748): `25rb`, `1,5jt`, `25.000`, `Rp25000`. Kalau ada beberapa angka, dipilih yang paling mirip uang. Pada `bensin 50.000 untuk 2 motor`, yang dipilih 50.000. `2 juta 500 ribu` dijumlahkan jadi 2.500.000.

## 3. Sorting (`insertion_sort` baris 245)

Cara kerjanya seperti menyusun kartu di tangan: ambil satu kartu, geser kartu yang lebih besar ke kanan, lalu selipkan.

- `void *base` dan `size_t size`: fungsi ini bisa mengurutkan array struct apa saja, karena data dipindah dengan `memcpy` sebesar `size` byte.
- `Comparator cmp` adalah **function pointer**, yaitu variabel yang menyimpan alamat fungsi pembanding. Hasil positif berarti urutan dua item harus ditukar.
- `sort_tugas_by()` (baris 299) memilih pembanding sesuai dropdown: deadline, prioritas, atau nama. Algoritma sort-nya tetap sama.
- Tugas yang sudah selesai selalu di bawah, karena `selesai` dibandingkan paling dulu.

## 4. File I/O (`save_all` baris 345, `load_all` baris 378)

- Tiga file: `data/tugas.txt`, `data/pengeluaran.txt`, `data/pengingat.txt`.
- Satu baris satu data, dipisah `|`. Contoh tugas: `1|laporan UAS|20261216|3|0` (id, judul, deadline, prioritas, selesai).
- `save_all()` menulis ulang semua file setiap ada perubahan (`fprintf` ke file sementara `.tmp`, lalu `rename` menggantikan file asli, supaya data tidak rusak kalau program mati di tengah jalan). Kalau `fopen`, `ferror`, atau `fclose` gagal, user diberi pesan "GAGAL menyimpan" (`simpan()`).
- `load_all()` dipanggil sekali saat server mulai (`fgets`, `split_fields`, `atoi`). Karena itu data tetap ada setelah restart. Angka yang tidak wajar (misalnya prioritas 7) diganti nilai bawaan supaya server tidak crash.
- Tanda `|` dari input user diganti spasi (`copy_clean`) agar format file tidak rusak.

## 5. Searching (`cmd_cari` baris 1036)

Perintah `cari makan` memakai **sequential search**: tiap data di tiga array diperiksa satu per satu, dan yang mengandung kata itu ditampilkan (maksimal 8). `contains_ci()` mencocokkan huruf demi huruf tanpa membedakan besar dan kecil. Kompleksitasnya sebanding dengan jumlah data, O(n). Binary search tidak dipakai karena yang dicari potongan kata di tengah teks, bukan kunci yang terurut.

## 6. Ubah data (`cmd_ubah` baris 1162)

`ubah tugas 1 deadline lusa` mencari data berdasarkan nomor, menyalinnya, lalu mengganti **hanya bagian yang disebut** (parser yang sama dipakai lagi). Data asli baru ditimpa kalau semuanya valid, jadi perintah yang salah tidak merusak data.

`ubah_tugas`, `ubah_catat`, dan `ubah_ingat` menangani tiap jenis; `cmd_ubah` hanya memilih salah satunya.

**Urungkan (`batal`):** data yang terakhir dihapus disalin ke variabel `sampah`, lalu bisa dimasukkan lagi ke array. Hanya satu tingkat.

## 7. Notifikasi dan grafik (`public/app.js`)

- `cekPengingat()` berjalan tiap 5 detik, membandingkan waktu pengingat dengan jam komputer, lalu memunculkan pesan, bunyi (Web Audio), dan notifikasi browser. **Halaman Asis harus terbuka**, dan browser butuh satu klik dulu sebelum boleh berbunyi.
- `renderGrafik()` menjumlahkan pengeluaran tiap hari selama 7 hari terakhir, lalu tinggi batang diatur dengan CSS. Tanpa library.

## 5 pertanyaan yang mungkin ditanyakan

**1. Apa itu function pointer, dan dipakai di mana?**
Variabel yang menyimpan alamat fungsi. Dipakai di `insertion_sort`: cara membandingkan bisa diganti tanpa menulis ulang algoritmanya.

**2. Kenapa insertion sort? Berapa kompleksitasnya?**
Datanya kecil (maksimal 200 per jenis), kodenya sederhana, dan stabil. Kasus terburuk dan rata-rata O(n²), kasus terbaik O(n) kalau data sudah urut.

**3. Kenapa array statis, bukan linked list?**
Lebih sederhana dan batasnya jelas (`MAX_ITEM` 200). Kelemahannya kapasitas tetap, dan menghapus harus menggeser data dengan `memmove`. Memori dinamis (`malloc`, `realloc`, `free`) dipakai untuk buffer JSON.

**4. Bagaimana browser berkomunikasi dengan program C?**
Lewat HTTP. Browser mengirim permintaan teks ke port 8080. Program C membacanya dari socket, lalu membalas header dan isi (HTML atau JSON).

**5. Apa kelemahan program ini?**
Hanya melayani satu koneksi dalam satu waktu. Belum ada login, jadi mode `lan` membuka data ke siapa pun di Wi-Fi yang sama (bawaannya hanya komputer sendiri). Semua file ditulis ulang tiap ada perubahan, kurang efisien untuk data besar. Parser hanya mengenali pola tertentu (bukan AI).
