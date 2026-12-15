/* lang/sonix_tr.inc.c - textos de las funciones que faltaban frente a Sonix (sonix gap, 15-12):
 * limite de carga (power.inc.c), AutoEq en el PEQ (autoeq.inc.c), Historial y Mas escuchadas
 * (history.inc.c + music.inc.c). Una fila: { clave, es, en, fr, de, it, ja, ko, pl, ru, zh-Hans,
 * th, zh-Hant, uk } (orden de LANG_*). La clave es el literal en espanol o un id para textos
 * largos. La consulta sxtr_lookup() la hace tr_lang() (i18n.inc.c). */
static const char *const SXTR[][LANG_N + 1] = {
    /* limite de carga */
    { "Límite de carga", "Límite de carga", "Charge Limit", "Limite de charge", "Ladegrenze", "Limite di carica", "充電の上限", "충전 한도", "Limit ładowania", "Предел заряда", "充电上限", "ขีดจำกัดการชาร์จ", "充電上限", "Межа заряджання" },
    { "80 %", "80 %", "80%", "80 %", "80 %", "80%", "80%", "80%", "80%", "80 %", "80%", "80%", "80%", "80 %" },
    { "85 %", "85 %", "85%", "85 %", "85 %", "85%", "85%", "85%", "85%", "85 %", "85%", "85%", "85%", "85 %" },
    { "90 %", "90 %", "90%", "90 %", "90 %", "90%", "90%", "90%", "90%", "90 %", "90%", "90%", "90%", "90 %" },
    { "CHGLIM_HELP",
      "Enchufado, el HiBy deja de cargar al llegar a ese nivel y vuelve a cargar al bajar 5 puntos. Mantener la batería por debajo del 100 % alarga su vida.",
      "When plugged in, the HiBy stops charging at this level and starts again 5 points lower. Keeping the battery below 100% makes it last longer.",
      "Branché, le HiBy arrête de charger à ce niveau et reprend 5 points plus bas. Garder la batterie sous 100 % prolonge sa durée de vie.",
      "Am Kabel hört der HiBy bei diesem Stand auf zu laden und lädt 5 Punkte darunter weiter. Unter 100 % hält die Batterie länger.",
      "Collegato, l’HiBy smette di caricare a questo livello e riprende 5 punti sotto. Tenere la batteria sotto il 100% la fa durare di più.",
      "接続中はこのレベルで充電を止め、5ポイント下がると再開します。100%未満に保つとバッテリーが長持ちします。",
      "연결된 상태에서 이 수준에 도달하면 충전을 멈추고 5포인트 낮아지면 다시 충전합니다. 100% 미만으로 유지하면 배터리 수명이 늘어납니다.",
      "Po podłączeniu HiBy przestaje ładować na tym poziomie i wznawia 5 punktów niżej. Bateria poniżej 100% dłużej wytrzyma.",
      "При подключении HiBy прекращает зарядку на этом уровне и возобновляет её на 5 пунктов ниже. Заряд ниже 100 % продлевает жизнь батареи.",
      "接通电源时，HiBy 会在此电量停止充电，降低 5 个百分点后再继续。保持电量低于 100% 可延长电池寿命。",
      "เมื่อเสียบสาย HiBy จะหยุดชาร์จที่ระดับนี้ และชาร์จต่อเมื่อลดลง 5 จุด การเก็บแบตเตอรี่ให้ต่ำกว่า 100% ช่วยยืดอายุแบตเตอรี่",
      "接上電源時，HiBy 會在此電量停止充電，降低 5 個百分點後再繼續。保持電量低於 100% 可延長電池壽命。",
      "Під час заряджання HiBy зупиняється на цьому рівні й продовжує на 5 пунктів нижче. Заряд нижче 100 % подовжує життя батареї." },
    /* AutoEq */
    { "Buscar en AutoEq…", "Buscar en AutoEq…", "Search AutoEq…", "Rechercher dans AutoEq…", "In AutoEq suchen …", "Cerca in AutoEq…", "AutoEqで検索…", "AutoEq에서 검색…", "Szukaj w AutoEq…", "Поиск в AutoEq…", "在 AutoEq 中搜索…", "ค้นหาใน AutoEq…", "在 AutoEq 中搜尋…", "Пошук в AutoEq…" },
    { "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq", "AutoEq" },
    { "Modelo de auriculares", "Modelo de auriculares", "Headphone model", "Modèle de casque", "Kopfhörermodell", "Modello di cuffie", "ヘッドホンのモデル", "헤드폰 모델", "Model słuchawek", "Модель наушников", "耳机型号", "รุ่นหูฟัง", "耳機型號", "Модель навушників" },
    { "Descargando el catálogo de AutoEq…", "Descargando el catálogo de AutoEq…", "Downloading the AutoEq catalogue…", "Téléchargement du catalogue AutoEq…", "AutoEq-Katalog wird geladen …", "Download del catalogo AutoEq…", "AutoEqのカタログをダウンロード中…", "AutoEq 목록 다운로드 중…", "Pobieranie katalogu AutoEq…", "Загрузка каталога AutoEq…", "正在下载 AutoEq 目录…", "กำลังดาวน์โหลดแคตตาล็อก AutoEq…", "正在下載 AutoEq 目錄…", "Завантаження каталогу AutoEq…" },
    { "%d RESULTADOS", "%d RESULTADOS", "%d RESULTS", "%d RÉSULTATS", "%d ERGEBNISSE", "%d RISULTATI", "%d件の結果", "결과 %d개", "WYNIKI: %d", "РЕЗУЛЬТАТОВ: %d", "%d 个结果", "%d ผลลัพธ์", "%d 個結果", "РЕЗУЛЬТАТІВ: %d" },
    { "%d DE %d RESULTADOS", "%d DE %d RESULTADOS", "%d OF %d RESULTS", "%d SUR %d RÉSULTATS", "%d VON %d ERGEBNISSEN", "%d DI %d RISULTATI", "%d件 / 全%d件", "결과 %d/%d개", "WYNIKI: %d Z %d", "%d ИЗ %d РЕЗУЛЬТАТОВ", "%d / %d 个结果", "%d จาก %d ผลลัพธ์", "%d / %d 個結果", "%d З %d РЕЗУЛЬТАТІВ" },
    { "AEQ_HELP",
      "Perfiles de AutoEq (Jaakko Pasanen, licencia MIT), medidos por oratory1990, crinacle y otros. El elegido se guarda como preajuste del PEQ y se aplica.",
      "Profiles from AutoEq (Jaakko Pasanen, MIT licence), measured by oratory1990, crinacle and others. The one you pick is saved as a PEQ preset and applied.",
      "Profils AutoEq (Jaakko Pasanen, licence MIT), mesurés par oratory1990, crinacle et d’autres. Celui choisi est enregistré comme préréglage PEQ et appliqué.",
      "Profile von AutoEq (Jaakko Pasanen, MIT-Lizenz), gemessen von oratory1990, crinacle und anderen. Das gewählte wird als PEQ-Voreinstellung gesichert und angewendet.",
      "Profili di AutoEq (Jaakko Pasanen, licenza MIT), misurati da oratory1990, crinacle e altri. Quello scelto viene salvato come preset PEQ e applicato.",
      "AutoEq（Jaakko Pasanen、MITライセンス）のプロファイル。測定は oratory1990、crinacle ほか。選んだものはPEQのプリセットとして保存され、適用されます。",
      "AutoEq(Jaakko Pasanen, MIT 라이선스) 프로필로, oratory1990, crinacle 등이 측정했습니다. 선택한 프로필은 PEQ 프리셋으로 저장되고 적용됩니다.",
      "Profile z AutoEq (Jaakko Pasanen, licencja MIT), zmierzone przez oratory1990, crinacle i innych. Wybrany zapisuje się jako preset PEQ i zostaje zastosowany.",
      "Профили AutoEq (Jaakko Pasanen, лицензия MIT), измерения oratory1990, crinacle и других. Выбранный сохраняется как пресет PEQ и применяется.",
      "AutoEq 配置文件（Jaakko Pasanen，MIT 许可），由 oratory1990、crinacle 等测量。所选配置会保存为 PEQ 预设并应用。",
      "โปรไฟล์จาก AutoEq (Jaakko Pasanen สัญญาอนุญาต MIT) วัดโดย oratory1990, crinacle และอื่น ๆ โปรไฟล์ที่เลือกจะบันทึกเป็นพรีเซ็ต PEQ และนำไปใช้",
      "AutoEq 設定檔（Jaakko Pasanen，MIT 授權），由 oratory1990、crinacle 等測量。所選設定檔會儲存為 PEQ 預設並套用。",
      "Профілі AutoEq (Jaakko Pasanen, ліцензія MIT), виміряні oratory1990, crinacle та іншими. Вибраний зберігається як пресет PEQ і застосовується." },
    { "AEQ_NONE",
      "Sin resultados. Prueba con menos palabras, por ejemplo «HD 600» o «Aria».",
      "No results. Try fewer words, for example “HD 600” or “Aria”.",
      "Aucun résultat. Essayez avec moins de mots, par exemple « HD 600 » ou « Aria ».",
      "Keine Ergebnisse. Versuche weniger Wörter, z. B. „HD 600“ oder „Aria“.",
      "Nessun risultato. Prova con meno parole, ad esempio «HD 600» o «Aria».",
      "結果がありません。「HD 600」や「Aria」など、短い語で試してください。",
      "결과가 없습니다. ‘HD 600’이나 ‘Aria’처럼 단어를 줄여 보세요.",
      "Brak wyników. Spróbuj mniej słów, np. „HD 600” lub „Aria”.",
      "Ничего не найдено. Попробуйте меньше слов, например «HD 600» или «Aria».",
      "没有结果。请减少关键词，例如“HD 600”或“Aria”。",
      "ไม่พบผลลัพธ์ ลองใช้คำให้น้อยลง เช่น “HD 600” หรือ “Aria”",
      "沒有結果。請減少關鍵字，例如「HD 600」或「Aria」。",
      "Нічого не знайдено. Спробуйте менше слів, наприклад «HD 600» або «Aria»." },
    { "No se pudo descargar el perfil", "No se pudo descargar el perfil", "Couldn’t download the profile", "Impossible de télécharger le profil", "Profil konnte nicht geladen werden", "Impossibile scaricare il profilo", "プロファイルをダウンロードできません", "프로필을 다운로드할 수 없음", "Nie udało się pobrać profilu", "Не удалось загрузить профиль", "无法下载配置文件", "ดาวน์โหลดโปรไฟล์ไม่ได้", "無法下載設定檔", "Не вдалося завантажити профіль" },
    { "El perfil no se pudo leer", "El perfil no se pudo leer", "The profile couldn’t be read", "Le profil est illisible", "Profil nicht lesbar", "Impossibile leggere il profilo", "プロファイルを読み込めません", "프로필을 읽을 수 없음", "Nie można odczytać profilu", "Не удалось прочитать профиль", "无法读取配置文件", "อ่านโปรไฟล์ไม่ได้", "無法讀取設定檔", "Не вдалося прочитати профіль" },
    { "Aplicado: %s", "Aplicado: %s", "Applied: %s", "Appliqué : %s", "Angewendet: %s", "Applicato: %s", "適用済み：%s", "적용됨: %s", "Zastosowano: %s", "Применено: %s", "已应用：%s", "ใช้แล้ว: %s", "已套用：%s", "Застосовано: %s" },
    /* Historial y Mas escuchadas */
    { "Historial", "Historial", "History", "Historique", "Verlauf", "Cronologia", "履歴", "기록", "Historia", "История", "历史记录", "ประวัติ", "歷史記錄", "Історія" },
    { "Ayer", "Ayer", "Yesterday", "Hier", "Gestern", "Ieri", "昨日", "어제", "Wczoraj", "Вчера", "昨天", "เมื่อวาน", "昨天", "Учора" },
    { "MU_HIST_EMPTY", "Aún no has escuchado nada", "Nothing played yet", "Rien écouté pour l’instant", "Noch nichts gehört", "Ancora nessun ascolto", "まだ何も再生していません", "아직 재생한 곡이 없음", "Jeszcze nic nie słuchano", "Пока ничего не слушали", "还没有播放记录", "ยังไม่ได้ฟังเพลงใด", "還沒有播放記錄", "Ще нічого не слухали" },
    { "MU_TOP_EMPTY", "Escucha música para verla aquí", "Play some music to see it here", "Écoutez de la musique pour la voir ici", "Hör Musik, um sie hier zu sehen", "Ascolta musica per vederla qui", "再生した曲がここに表示されます", "음악을 들으면 여기에 표시됩니다", "Słuchaj muzyki, by ją tu zobaczyć", "Слушайте музыку — она появится здесь", "播放音乐后会显示在这里", "ฟังเพลงแล้วจะแสดงที่นี่", "播放音樂後會顯示在這裡", "Слухайте музику — вона з’явиться тут" },
    { "MU_TOP_FOOT", "De tus últimas 2000 reproducciones", "From your last 2,000 plays", "Sur vos 2 000 dernières écoutes", "Aus deinen letzten 2000 Wiedergaben", "Dagli ultimi 2000 ascolti", "直近2000回の再生から", "최근 2000회 재생 기준", "Z ostatnich 2000 odtworzeń", "Из последних 2000 прослушиваний", "基于最近 2000 次播放", "จากการเล่น 2000 ครั้งล่าสุด", "根據最近 2000 次播放", "З останніх 2000 прослуховувань" },
    /* AutoEq profiles that ship inside ByOS (15-12) */
    { "Incluido en ByOS", "Incluido en ByOS", "Included in ByOS", "Inclus dans ByOS", "In ByOS enthalten", "Incluso in ByOS", "ByOS に内蔵", "ByOS에 포함", "Wbudowany w ByOS", "Встроен в ByOS", "ByOS 内置", "มีใน ByOS", "ByOS 內建", "Вбудований у ByOS" },
};
static const char *sxtr_lookup(const char *s, int l)
{
    if (!lang_ok(l)) return 0;
    for (unsigned i = 0; i < sizeof SXTR / sizeof SXTR[0]; i++) if (!strcmp(SXTR[i][0], s)) return SXTR[i][1 + l];
    return 0;
}
