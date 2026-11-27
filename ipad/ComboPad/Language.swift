import Foundation

/// Язык интерфейса ComboPad на iPad.
enum AppLanguage: String, CaseIterable, Identifiable {
    case system  // как на iPad (в том числе язык, выбранный для ComboPad в «Настройках» iPad)
    case ru
    case en

    var id: String { rawValue }

    var title: String {
        switch self {
        case .system: return tr("Как на iPad", "Same as iPad")
        case .ru: return "Русский"
        case .en: return "English"
        }
    }
}

/// Текст на языке интерфейса: tr("Подключено", "Connected").
func tr(_ ru: String, _ en: String) -> String {
    L10n.english ? en : ru
}

enum L10n {
    static let storageKey = "uiLanguage"

    /// Интерфейс сейчас на английском. Запуск с «-uiLanguage en» (снимки экранов) тоже работает.
    private(set) static var english: Bool =
        resolve(AppLanguage(rawValue: UserDefaults.standard.string(forKey: storageKey) ?? "") ?? .system)

    static func apply(_ language: AppLanguage) {
        english = resolve(language)
    }

    /// «Как на iPad»: русский, если в списке языков iPad русский стоит раньше английского; иначе английский.
    static func resolve(_ language: AppLanguage) -> Bool {
        switch language {
        case .ru: return false
        case .en: return true
        case .system:
            for code in Locale.preferredLanguages {
                let c = code.lowercased()
                if c.hasPrefix("ru") { return false }
                if c.hasPrefix("en") { return true }
            }
            return true
        }
    }

    // MARK: - Готовые названия кнопок

    /// Готовые кнопки и профили хранятся с русскими названиями (так они уже сохранены у людей),
    /// а на экран выводятся на языке интерфейса. Свои названия показываются как написаны.
    static func builtIn(_ title: String) -> String {
        guard english else { return title }
        return builtInNames[title] ?? title
    }

    private static let builtInNames: [String: String] = [
        "Пробел": "Space",
        "Отмена": "Undo",
        "Повтор": "Redo",
        "Кисть −": "Brush −",
        "Кисть +": "Brush +",
        "Копир.": "Copy",
        "Вставить": "Paste",
        "Вырезать": "Cut",
        "Сохранить": "Save",
        "Выдел. всё": "Select all",
        "Снять выдел.": "Deselect",
        "Масштаб +": "Zoom +",
        "Масштаб −": "Zoom −",
        "По экрану": "Fit screen",
        "Кисть (B)": "Brush (B)",
        "Ластик (E)": "Eraser (E)",
        "Пипетка (I)": "Eyedropper (I)",
        "Перо (P)": "Pen (P)",
        "Лассо (L)": "Lasso (L)",
        "Выделение (M)": "Marquee (M)",
        "Перемещение (V)": "Move (V)",
        "Заливка (G)": "Fill (G)",
        "Рука (H)": "Hand (H)",
        "Поворот (R)": "Rotate (R)",
        "Трансформ.": "Transform",
        "Новый слой": "New layer",
        "Кисть": "Brush",
        "Ластик": "Eraser",
        "Пипетка": "Eyedropper",
        "Лассо": "Lasso",
        "Перемещение": "Move",
        "Поворот вида": "Rotate view",
        "Выделение": "Select",
        "Зеркало вида": "Flip view",
        "Перо": "Pen",
        "Заливка": "Fill",
        "Остальные программы": "Other apps",
    ]

    // MARK: - Тексты от программы на ПК

    /// Программа на ПК присылает сообщения по-русски (ошибки видео, второй монитор, названия мониторов).
    /// В английском интерфейсе известные фразы переводятся; технические подробности остаются как есть.
    static func fromPC(_ text: String) -> String {
        guard english, !text.isEmpty else { return text }
        var out = text
        for (ru, en) in pcPhrases where out.contains(ru) {
            out = out.replacingOccurrences(of: ru, with: en)
        }
        return out
    }

    /// Длинные фразы — раньше коротких, которые в них входят.
    private static let pcPhrases: [(String, String)] = [
        ("Для зеркала выберите в окне ComboPad на ПК («Перо и экран») один монитор, а не «Все мониторы».",
         "For Mirror, choose one monitor (not “All monitors”) in the ComboPad window on the PC: Pen & screen."),
        ("Для зеркала выберите в меню ComboPad на ПК один монитор (не «Все мониторы»)",
         "For Mirror, choose one monitor (not “All monitors”) in ComboPad on the PC"),
        ("На ПК не установлен драйвер второго монитора Parsec VDD.",
         "The Parsec VDD second-monitor driver isn't installed on the PC."),
        ("Окно ComboPad на ПК → «Второй монитор».", "ComboPad window on the PC → Second monitor."),
        ("Меню ComboPad на ПК → «Драйвер второго монитора».", "ComboPad on the PC → Second monitor driver."),
        ("Драйвер Parsec VDD отключён в диспетчере устройств Windows — включите его.",
         "The Parsec VDD driver is disabled in Windows Device Manager — enable it."),
        ("Драйвер Parsec VDD установлен — перезагрузите ПК.", "The Parsec VDD driver is installed — restart the PC."),
        ("Драйвер Parsec VDD работает с ошибкой — переустановите его.",
         "The Parsec VDD driver has a problem — reinstall it."),
        ("Нет доступа к драйверу Parsec VDD (ошибка ", "No access to the Parsec VDD driver (error "),
        ("Запустите ComboPad на ПК от имени администратора.", "Run ComboPad on the PC as administrator."),
        ("Подключаю второй монитор…", "Connecting the second monitor…"),
        ("Windows не подключила виртуальный монитор после настройки.",
         "Windows didn't attach the virtual monitor after setup."),
        ("Windows не подключила виртуальный монитор. Попробуйте переподключить iPad.",
         "Windows didn't attach the virtual monitor. Try reconnecting the iPad."),
        ("Добавляю разрешение iPad в драйвер — подтвердите запрос Windows на ПК",
         "Adding the iPad resolution to the driver — confirm the Windows prompt on the PC"),
        ("Не удалось захватить экран: ", "Couldn't capture the screen: "),
        ("Видеокодировщик не работает: ", "The video encoder doesn't work: "),
        ("Видеокодировщик: ", "Video encoder: "),
        ("в системе нет кодировщика H.264 (для Windows N установите Media Feature Pack)",
         "this PC has no H.264 encoder (on Windows N, install the Media Feature Pack)"),
        ("монитор не найден среди выходов видеокарт", "the monitor isn't among the graphics card outputs"),
        ("GDI: не удалось создать буфер", "GDI: couldn't create a buffer"),
        ("пустая область экрана", "empty screen area"),
        ("нет IDXGIOutput1", "no IDXGIOutput1"),
        ("нет DXGI", "no DXGI"),
        ("Монитор не найден", "Monitor not found"),
        ("Тестовая картинка", "Test pattern"),
        ("iPad — второй монитор", "iPad — second monitor"),
        ("Все мониторы", "All monitors"),
        (", основной)", ", primary)"),
        ("Монитор ", "Monitor "),
        ("отклонено на ПК", "declined on the PC"),
        ("время вышло", "time ran out"),
        ("кодировщик", "encoder"),
    ]
}
