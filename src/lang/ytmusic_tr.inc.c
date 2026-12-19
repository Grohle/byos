/* lang/ytmusic_tr.inc.c - texts of the Online Music interface (ytmusic*.inc.c) in the 13
 * languages. Only the interface is here: what names or describes a service (the label of its
 * tab, the help paragraph, the legal notice) comes from the provider package's service.ini.
 * One row: { key, es, en, fr, de, it, ja, ko, pl, ru, zh-Hans, th, zh-Hant, uk } (LANG_* order).
 * Common labels (Ajustes, Atrás, Reproducir, Aleatorio, Reintentar...) come from the shared
 * tables; only the app's own texts are here. */
static const char *const YMTR[][LANG_N + 1] = {
    { "Música online", "Música online", "Online Music", "Musique en ligne", "Online-Musik", "Musica online", "ネット音楽", "온라인 음악", "Muzyka online", "Музыка онлайн", "在线音乐", "เพลงออนไลน์", "線上音樂", "Музика онлайн" },   /* the app's own name (launcher label, App Store row, header title) */
    { "Buscar música", "Buscar música", "Search music", "Rechercher de la musique", "Musik suchen", "Cerca musica", "音楽を検索", "음악 검색", "Szukaj muzyki", "Поиск музыки", "搜索音乐", "ค้นหาเพลง", "搜尋音樂", "Пошук музики" },
    { "Canciones", "Canciones", "Songs", "Titres", "Titel", "Brani", "曲", "곡", "Utwory", "Треки", "歌曲", "เพลง", "歌曲", "Треки" },
    { "Álbumes", "Álbumes", "Albums", "Albums", "Alben", "Album", "アルバム", "앨범", "Albumy", "Альбомы", "专辑", "อัลบั้ม", "專輯", "Альбоми" },
    { "Artistas", "Artistas", "Artists", "Artistes", "Künstler", "Artisti", "アーティスト", "아티스트", "Artyści", "Артисты", "歌手", "ศิลปิน", "歌手", "Виконавці" },
    { "Listas", "Listas", "Playlists", "Playlists", "Playlists", "Playlist", "プレイリスト", "재생목록", "Playlisty", "Плейлисты", "歌单", "เพลย์ลิสต์", "播放清單", "Плейлисти" },
    { "canciones", "canciones", "songs", "titres", "Titel", "brani", "曲", "곡", "utworów", "треков", "首歌曲", "เพลง", "首歌曲", "треків" },
    { "Buscando…", "Buscando…", "Searching…", "Recherche…", "Suchen …", "Ricerca…", "検索中…", "검색 중…", "Wyszukiwanie…", "Поиск…", "正在搜索…", "กำลังค้นหา…", "正在搜尋…", "Пошук…" },   /* = books_tr/wireless_tr: this table is looked up first */
    { "Escribe al menos dos letras", "Escribe al menos dos letras", "Type at least two letters", "Saisissez au moins deux lettres", "Gib mindestens zwei Buchstaben ein", "Scrivi almeno due lettere", "2文字以上入力してください", "두 글자 이상 입력하세요", "Wpisz co najmniej dwie litery", "Введите хотя бы две буквы", "请至少输入两个字符", "พิมพ์อย่างน้อยสองตัวอักษร", "請至少輸入兩個字元", "Введіть щонайменше дві літери" },
    { "Busca canciones, álbumes, artistas y listas", "Busca canciones, álbumes, artistas y listas", "Search songs, albums, artists and playlists", "Recherchez des titres, albums, artistes et playlists", "Suche Titel, Alben, Künstler und Playlists", "Cerca brani, album, artisti e playlist", "曲、アルバム、アーティスト、プレイリストを検索", "곡, 앨범, 아티스트, 재생목록 검색", "Szukaj utworów, albumów, artystów i playlist", "Поиск треков, альбомов, исполнителей и плейлистов", "搜索歌曲、专辑、歌手和歌单", "ค้นหาเพลง อัลบั้ม ศิลปิน และเพลย์ลิสต์", "搜尋歌曲、專輯、歌手和播放清單", "Пошук треків, альбомів, виконавців і плейлистів" },
    { "No hay nada que mostrar", "No hay nada que mostrar", "Nothing to show", "Rien à afficher", "Nichts anzuzeigen", "Niente da mostrare", "表示するものがありません", "표시할 항목이 없습니다", "Brak treści do wyświetlenia", "Нечего показать", "没有可显示的内容", "ไม่มีรายการให้แสดง", "沒有可顯示的內容", "Немає що показати" },
    { "Preparando… %d%%", "Preparando… %d%%", "Preparing… %d%%", "Préparation… %d%%", "Wird vorbereitet… %d%%", "Preparazione… %d%%", "準備中… %d%%", "준비 중… %d%%", "Przygotowanie… %d%%", "Подготовка… %d%%", "正在准备… %d%%", "กำลังเตรียม… %d%%", "正在準備… %d%%", "Підготовка… %d%%" },
    { "No se pudo reproducir", "No se pudo reproducir", "Couldn't Play", "Lecture impossible", "Wiedergabe fehlgeschlagen", "Impossibile riprodurre", "再生できませんでした", "재생할 수 없음", "Nie udało się odtworzyć", "Не удалось воспроизвести", "无法播放", "เล่นไม่ได้", "無法播放", "Не вдалося відтворити" },
    { "En pausa", "En pausa", "Paused", "En pause", "Pausiert", "In pausa", "一時停止中", "일시 정지됨", "Wstrzymano", "Пауза", "已暂停", "หยุดชั่วคราว", "已暫停", "Пауза" },
    { "Reproduciendo", "Reproduciendo", "Playing", "Lecture en cours", "Wiedergabe", "In riproduzione", "再生中", "재생 중", "Odtwarzanie", "Воспроизведение", "正在播放", "กำลังเล่น", "播放中", "Відтворення" },
    { "Sin resultados", "Sin resultados", "No Results", "Aucun résultat", "Keine Ergebnisse", "Nessun risultato", "結果がありません", "결과 없음", "Brak wyników", "Нет результатов", "没有结果", "ไม่พบผลลัพธ์", "沒有結果", "Немає результатів" },
    { "Relay", "Relay", "Relay", "Relais", "Relay", "Relay", "リレー", "릴레이", "Przekaźnik", "Ретранслятор", "中继", "รีเลย์", "中繼", "Ретранслятор" },
    { "Sin configurar", "Sin configurar", "Not set", "Non configuré", "Nicht eingerichtet", "Non configurato", "未設定", "설정 안 됨", "Nie skonfigurowano", "Не настроено", "未配置", "ยังไม่ได้ตั้งค่า", "尚未設定", "Не налаштовано" },
    { "Tocar para probar", "Tocar para probar", "Tap to test", "Touchez pour tester", "Zum Testen tippen", "Tocca per provare", "タップしてテスト", "탭하여 테스트", "Dotknij, aby sprawdzić", "Нажмите для проверки", "点按测试", "แตะเพื่อทดสอบ", "點一下測試", "Торкніться для перевірки" },
    { "Probando…", "Probando…", "Testing…", "Test en cours…", "Teste…", "Verifica…", "テスト中…", "테스트 중…", "Sprawdzanie…", "Проверка…", "正在测试…", "กำลังทดสอบ…", "測試中…", "Перевірка…" },
    { "Sin conexión", "Sin conexión", "No connection", "Pas de connexion", "Keine Verbindung", "Nessuna connessione", "接続できません", "연결 안 됨", "Brak połączenia", "Нет подключения", "未连接", "ไม่มีการเชื่อมต่อ", "未連線", "Немає з'єднання" },
    { "Caché", "Caché", "Cache", "Cache", "Cache", "Cache", "キャッシュ", "캐시", "Pamięć podręczna", "Кэш", "缓存", "แคช", "快取", "Кеш" },
    { "Borrar caché", "Borrar caché", "Clear Cache", "Vider le cache", "Cache leeren", "Svuota cache", "キャッシュを消去", "캐시 지우기", "Wyczyść pamięć podręczną", "Очистить кэш", "清除缓存", "ล้างแคช", "清除快取", "Очистити кеш" },
    { "Caché borrada", "Caché borrada", "Cache Cleared", "Cache vidé", "Cache geleert", "Cache svuotata", "キャッシュを消去しました", "캐시를 지웠습니다", "Wyczyszczono pamięć podręczną", "Кэш очищен", "缓存已清除", "ล้างแคชแล้ว", "快取已清除", "Кеш очищено" },
    { "¿Borrar la caché de audio y carátulas?", "¿Borrar la caché de audio y carátulas?", "Clear the audio and artwork cache?", "Vider le cache audio et des pochettes ?", "Audio- und Cover-Cache leeren?", "Svuotare la cache di audio e copertine?", "音声とジャケットのキャッシュを消去しますか？", "오디오 및 커버 캐시를 지울까요?", "Wyczyścić pamięć audio i okładek?", "Очистить кэш аудио и обложек?", "要清除音频和封面缓存吗？", "ล้างแคชเสียงและปกหรือไม่", "要清除音訊和封面快取嗎？", "Очистити кеш аудіо та обкладинок?" },
    { "Dirección del relay", "Dirección del relay", "Relay address", "Adresse du relais", "Relay-Adresse", "Indirizzo del relay", "リレーのアドレス", "릴레이 주소", "Adres przekaźnika", "Адрес ретранслятора", "中继地址", "ที่อยู่รีเลย์", "中繼位址", "Адреса ретранслятора" },
    { "URL no válida", "URL no válida", "Invalid URL", "URL non valide", "Ungültige URL", "URL non valido", "無効な URL", "잘못된 URL", "Nieprawidłowy adres URL", "Неверный URL", "无效的网址", "URL ไม่ถูกต้อง", "網址無效", "Недійсна URL-адреса" },
    { "Configura el relay en Ajustes", "Configura el relay en Ajustes", "Set up the relay in Settings", "Configurez le relais dans Réglages", "Richte den Relay in den Einstellungen ein", "Configura il relay nelle Impostazioni", "設定でリレーを設定してください", "설정에서 릴레이를 구성하세요", "Skonfiguruj przekaźnik w Ustawieniach", "Настройте ретранслятор в настройках", "请在设置中配置中继", "ตั้งค่ารีเลย์ในการตั้งค่า", "請在設定中設定中繼", "Налаштуйте ретранслятор у настройках" },
    { "Abrir Ajustes", "Abrir Ajustes", "Open Settings", "Ouvrir les réglages", "Einstellungen öffnen", "Apri Impostazioni", "設定を開く", "설정 열기", "Otwórz Ustawienia", "Открыть настройки", "打开设置", "เปิดการตั้งค่า", "開啟設定", "Відкрити налаштування" },
};
static const char *ymtr_lookup(const char *s, int l)
{
    if (!lang_ok(l)) return 0;
    for (unsigned i = 0; i < sizeof YMTR / sizeof YMTR[0]; i++) if (!strcmp(YMTR[i][0], s)) return YMTR[i][1 + l];
    return 0;
}
