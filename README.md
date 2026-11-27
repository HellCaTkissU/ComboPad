# ComboPad 1.4

*[English below](#english)*

iPad Pro + Apple Pencil Pro как графический планшет и второй монитор для Windows.

**Скачать готовое:** [Releases](https://github.com/HellCaTkissU/ComboPad/releases/latest) — установщик `ComboPad-Setup-1.4.0.exe` для ПК и `ComboPad.ipa` для iPad.

**Почему файлы маленькие.** Программа для ПК написана на C++ без тяжёлых библиотек, а её окно рисует движок Edge WebView2 — он уже есть в Windows 10/11, его не нужно везти с собой. Приложение для iPad использует то, что встроено в iPadOS. Поэтому установщик весит около 4 МБ, а `.ipa` — меньше мегабайта, и это нормально.

## Три режима (переключатель вверху экрана iPad)
- **Монитор** — iPad становится настоящим вторым экраном Windows. Переносишь на него окна (Photoshop, Krita…) и рисуешь прямо по ним.
- **Зеркало** — экран выбранного монитора ПК показывается на iPad, рисуешь прямо по картинке.
- **Планшет** — как Wacom: картинки на iPad нет, смотришь на монитор ПК, задержка минимальная.

## Что умеет

**Apple Pencil Pro**
- Нажим с настраиваемой кривой (график прямо в настройках), наклон, вращение, наведение (курсор и контур кисти до касания).
- **Сжатие → радиальное меню** под кончиком ручки: наведи на пункт и отпусти — или коснись пункта.
- **Двойной тап** — ластик ↔ кисть. Оба действия настраиваются.
- Тактильный отклик в ручке.

**Пальцы** (настройка «Пальцы»)
- **Жесты** (по умолчанию):
  - ладонь можно класть на экран — один палец ничего не делает;
  - тап двумя пальцами — отмена, тремя — повтор;
  - двумя пальцами двигаешь, масштабируешь и поворачиваешь холст: Windows получает настоящие касания, и программа делает это сама, плавно.
- **Касания** — пальцы работают как сенсорный экран Windows.
- **Выключены** — только Pencil.

**Кнопки**
- **Боковая панель** (слева или справа): Ctrl, Alt, Shift, Пробел, Отмена, Повтор, размер кисти, инструменты.
  - Кнопки-модификаторы держатся, пока на них палец.
  - Короткий тап «залипает» (оранжевая подсветка) до следующего тапа.
- **Профили под программы.** Панель и радиальное меню сами меняются под программу, открытую на ПК: Photoshop, Krita, Clip Studio Paint, остальные. Всё редактируется: ⚙️ → «Профили кнопок». Можно добавить своё сочетание клавиш.

**Язык** — русский или английский, и на iPad, и на ПК. Меняется сразу, без перезапуска.
- iPad: ⚙️ → «Язык · Language» или переключатель на первом экране знакомства. По умолчанию — как на iPad.
- ПК: окно ComboPad → «Программа» → «Язык · Language» или меню значка у часов. По умолчанию — как в Windows. Установщик открывается на том же языке, и в нём тоже есть переключатель RU / EN.

**Видео** («Зеркало» и «Монитор»)
- H.264. Сжимает видеокарта (NVIDIA, AMD, Intel), а если её кодировщик недоступен — процессор. На iPad видео декодируется аппаратно, кадр показывается сразу, без буфера.
- **Курсор Windows рисуется на iPad.** Пока Pencil над экраном, курсор следует за ручкой мгновенно.
- **«Мгновенный штрих»:** под Pencil сразу появляется тонкая временная линия и исчезает, когда кадр с ПК догоняет.
- **Качество:**
  - «Чётко» — 40 Мбит/с;
  - «Баланс» — 80% разрешения, 20 Мбит/с;
  - «Быстро» — 60% разрешения, 10 Мбит/с.
- **Частота:** 30, 60 или 120 к/с.
- Если экран не меняется, кадры не идут. Когда движение остановилось, картинка «доводится» до резкости.

**Второй монитор** («Монитор»)
- **Разрешение** — как у экрана iPad (iPad Pro 13" — 2752×2064). Повернёшь iPad — повернётся и монитор.
- **Расположение и масштаб:** справа, слева, сверху или снизу от остальных мониторов; масштаб интерфейса Windows (по умолчанию 200%).
- **Весь экран под Windows.** Панели прячутся, тап четырьмя пальцами показывает их.
- **Когда монитор исчезает:**
  - через 15 секунд после отключения iPad — короткий сбой кабеля окна не раскидает;
  - если ComboPad закроется или упадёт, драйвер уберёт монитор сам.

**Связь**
- **По кабелю:** переподключение само, задержка меньше всего. Нужен iTunes на ПК.
- **По Wi-Fi — кабель не нужен вообще:**
  - на iPad нажми «Подключить ПК по Wi-Fi» — ПК найдёт iPad в сети;
  - на iPad и в окне на ПК появится одинаковый 6-значный код — подтверди на обоих;
  - один раз привязал — дальше ПК находит iPad в сети сам, ничего нажимать не нужно;
  - если iPad хоть раз подключался кабелем, код тоже не нужен;
  - связь зашифрована (AES-256-GCM), чужие устройства подключиться не могут.

---

## Установка на ПК (Windows 10 1809+ / Windows 11)

1. **`ComboPad-Setup-1.4.0.exe`** со страницы [Releases](https://github.com/HellCaTkissU/ComboPad/releases/latest) — запусти. Откроется установщик:
   - папка (по умолчанию `%LOCALAPPDATA%\Programs\ComboPad`, права администратора не нужны) — кнопка «Обзор…»;
   - ярлыки на рабочем столе и в «Пуске», запуск вместе с Windows, «Запустить после установки».
   - Если Windows предупредит «Windows защитил ваш компьютер» — «Подробнее» → «Выполнить в любом случае» (у программы нет платной цифровой подписи).
   - Запущенный ещё раз, установщик сам видит установленную версию и предлагает «Обновить», «Переустановить» или «Откатить». Три прежние версии хранятся для отката.
   - Удаление — как у обычной программы: Параметры → Приложения → ComboPad → «Удалить» (спросит, удалить ли настройки и привязку iPad).
   - Тихая установка: `ComboPad-Setup-1.4.0.exe --yes [папка] [--no-start]`.
2. **Окно ComboPad** откроется само. В нём всё, что нужно:
   - **Обзор** — подключён ли iPad, по кабелю или Wi-Fi, какой режим на iPad, сколько событий пера и кадров видео идёт, и список «Готовность»: что ещё нужно на этом ПК;
   - **Перо и экран** — карта мониторов: нажми на монитор, которым управляет перо; советы для Krita, Clip Studio и Photoshop;
   - **Подключение** — кабель и Wi-Fi, привязанный iPad, «Забыть iPad»;
   - **Второй монитор** — драйвер Parsec VDD и проверка видео;
   - **Программа** — автозапуск, проверка обновлений, светлое или тёмное оформление, язык, журнал, выход.

   Закрытое окно не выключает ComboPad: он работает у часов (значок с пером: 🟢 подключено, 🟠 ждём iPad, ⚪ нет службы Apple). Щелчок по значку открывает окно, правый щелчок — короткое меню.
3. **iTunes с сайта Apple** (не из Microsoft Store) — **только для кабеля**. Он ставит службу Apple Mobile Device, через неё идёт связь с iPad по кабелю. Если подключаешься только по Wi-Fi, iTunes не нужен. Кнопка «Скачать iTunes» есть в окне ComboPad → «Подключение».
4. **Драйвер второго монитора Parsec VDD** — нужен только для режима «Монитор». Бесплатный, подписанный, рекомендуемая версия — `parsec-vdd-0.41.0.0.exe`. Окно ComboPad → «Второй монитор» покажет, установлен ли он, и откроет страницу загрузки.

**Обновления.** ComboPad сам проверяет новые версии на странице [Releases](https://github.com/HellCaTkissU/ComboPad/releases) (при запуске и раз в 6 часов, можно выключить). Когда выйдет новая, в окне появится «Обновить»: установщик скачается, проверится по SHA-256 и поставит новую версию, настройки сохранятся.

### Настрой программу для рисования
| Программа | Что сделать |
|---|---|
| **Photoshop** | Ничего, работает сразу (Windows Ink). Для жестов двумя пальцами: Настройки → Инструменты → «Жесты касания» |
| **Krita** | Настройки → Настроить Krita → Параметры планшета → **Windows 8+ Pointer Input** |
| **Clip Studio Paint** | Файл → Параметры → Планшет → **TabletPC**, перезапустить |
| **Blender, OneNote, Paint** | Ничего |

Если мешает «нажать и удерживать — правый клик»: Параметры → Bluetooth и устройства → Перо и Windows Ink — отключить.

---

## Установка на iPad

### Шаг 1. Получить `ComboPad.ipa`
**Проще всего** — скачать готовый со страницы [Releases](https://github.com/HellCaTkissU/ComboPad/releases/latest). Его собирает GitHub на своём Mac, свой Mac не нужен.

**Или собрать на Mac самому:**
1. Установить **Xcode** из App Store и **один раз открыть** его.
2. Скачать проект: `git clone https://github.com/HellCaTkissU/ComboPad.git` (или Code → Download ZIP на GitHub).
3. В Терминале: `cd ComboPad/ipad` и `bash build-ipa.sh`.
4. Рядом появится **`ComboPad.ipa`**.

Apple ID и аккаунт разработчика для сборки не нужны.

### Шаг 2. Поставить `.ipa` на iPad с Windows через Sideloadly
1. Скачать **Sideloadly** (sideloadly.io).
2. Подключить iPad кабелем, на iPad нажать «Доверять этому компьютеру».
3. В Sideloadly перетащить `ComboPad.ipa`, ввести Apple ID, нажать **Start**. *(Многие заводят для этого отдельный Apple ID.)*
4. На iPad один раз:
   - Настройки → Конфиденциальность и безопасность → **Режим разработчика** → включить;
   - Настройки → Основные → **VPN и управление устройством** → свой Apple ID → «Доверять».

**Раз в 7 дней** подпись бесплатного Apple ID истекает: ещё раз поставь **тот же** `.ipa` через Sideloadly (минута, пересобирать не нужно). С платным аккаунтом разработчика ($99 в год) подпись живёт год.

### Автосборка на GitHub
После каждого изменения кода GitHub сам собирает обе части (`.github/workflows/build.yml`) и делает снимки экранов iPad в симуляторе. Результаты — на вкладке **Actions** (нужен вход в GitHub). Готовые версии для всех — в **Releases**.

---

## Первый запуск
1. Запусти ComboPad на ПК — откроется его окно.
2. Открой ComboPad на iPad (покажется короткое знакомство) и подключи одним из способов:
   - **кабелем** — просто подключи iPad к ПК;
   - **по Wi-Fi** — на iPad нажми «Подключить ПК по Wi-Fi». Через пару секунд на iPad и в окне ComboPad на ПК появится одинаковый код: нажми «Код совпадает» на обоих.
3. Вверху на iPad появится имя ПК, а окно на ПК покажет «iPad подключён».
4. Выбери режим вверху на iPad и рисуй. ⚙️ — все настройки iPad; монитор для пера — в окне ComboPad на ПК.

## Если что-то не работает

| Что видно | Что делать |
|---|---|
| Значок серый: «нет службы Apple Mobile Device» | Для кабеля — установить iTunes с сайта Apple и перезагрузить ПК (окно ComboPad → «Подключение» → «Скачать iTunes»). Или подключиться по Wi-Fi кодом |
| «iPad не найден» | Проверить кабель; разблокировать iPad и нажать «Доверять»; другой USB-порт |
| «Откройте ComboPad на iPad» | Приложение должно быть на экране: свёрнутое iPadOS усыпляет |
| Нажим не работает в Krita/CSP | Переключить режим планшета (таблица выше) |
| Наклон кисти «зеркальный» | Запустить `ComboPad.exe --invert-tilt-x` или `--invert-tilt-y` |
| В программе от администратора перо не рисует | Запустить ComboPad тоже от администратора |
| Wi-Fi: ПК не находит iPad | iPad и ПК в одной сети (гостевая сеть роутера часто изолирует устройства); на iPad разрешить ComboPad «Локальную сеть» (Настройки iPad → Конфиденциальность → Локальная сеть); окно ComboPad → «Подключение» → «Подключаться по Wi-Fi» включено; брандмауэр Windows не блокирует ComboPad |
| Окно с кодом на ПК не появилось | Нажать «Подключить ПК по Wi-Fi» на iPad ещё раз; если на ПК нажимали «Нет» — ПК 10 минут не предлагает этот iPad снова (или перезапустить ComboPad на ПК) |
| Коды на iPad и ПК разные | Нажать «Отмена» на обоих: на связи не тот ПК. Попробовать ещё раз |
| «Зеркало»: «Видео недоступно» | Причина — на iPad. Окно ComboPad → «Второй монитор» → «Проверить видео» |
| «Зеркало»: «выберите один монитор» | В окне ComboPad → «Перо и экран» выбрано «Все мониторы» — выбрать один |
| Картинка дёргается | ⚙️ → качество «Быстро» или 30 к/с; кабель вместо Wi-Fi |
| Чёрный экран в окне UAC или в защищённых играх | Windows не даёт их захватывать — так и задумано |
| Не работает через удалённый рабочий стол | Windows не даёт захватывать экран удалённого сеанса — войти за самим ПК |
| «Монитор»: «не установлен драйвер второго монитора» | Установить Parsec VDD 0.41 (окно ComboPad → «Второй монитор») |
| «Монитор»: «Нет доступа к драйверу» | Запустить ComboPad от имени администратора |
| «Монитор»: картинка не на весь экран | Разрешение iPad не добавилось в драйвер: перезапустить ComboPad и согласиться на запрос Windows; не помогло — перезагрузить ПК |
| «Монитор»: картинка вверх ногами в книжной ориентации | Сообщить — это правка одной строки (направление поворота ⚠ не проверено на живом мониторе) |
| Окно ComboPad не открывается | Нужен Microsoft Edge WebView2 Runtime (есть в Windows 10/11; если его нет, ComboPad предложит скачать). Без окна всё работает через меню значка у часов |
| Что-то другое | Окно ComboPad → «Программа» → «Открыть журнал» — там подробно, что происходит |

---

## Сборка ПК-части
Нужны Visual Studio 2022 (или Build Tools) с C++ и CMake, для установщика — ещё Go:
```
powershell -File setup\build.ps1
```
Результат в `dist\`: `ComboPad-Setup-<версия>.exe`, его `.sha256` и `ComboPad.exe` (программа без установщика). Версия — в `windows/src/version.h`.

Только программа, без установщика:
```
cmake -S windows -B build -A x64
cmake --build build --config Release --clean-first
```
Собирать начисто (`--clean-first`): при частичной пересборке после изменения заголовков MSBuild иногда не пересобирает зависимые файлы. Если путь к папке проекта очень длинный, папку сборки лучше взять короткую (у MSBuild предел — 260 символов).

Окно программы — одна страница `windows/ui/app.html` (HTML, CSS и JS внутри). Её можно открыть в браузере без ComboPad: она покажет пример с кнопками «Подключено», «Ждём iPad», «Код»… А переменная `COMBOPAD_UI_HTML=путь\app.html` заставляет ComboPad.exe брать страницу из файла, без пересборки.

## Для разработчика

```
ComboPad/
├── DESIGN.md, PROTOCOL.md      проект и протокол
├── windows/
│   ├── ui/app.html             окно программы (страница для WebView2)
│   ├── res/                    значок, ресурсы exe, манифест
│   └── third_party/webview2/   WebView2Loader.dll (Microsoft, BSD)
├── windows/src/
│   ├── main.cpp                окно, значок у часов, команды окна, автозапуск, обновления
│   ├── webview.cpp             WebView2 без SDK (методы COM по номерам)
│   ├── updater.cpp, json.cpp   проверка и загрузка обновлений с GitHub
│   ├── session.cpp             поиск iPad (кабель/Wi-Fi), сообщения, защита Wi-Fi
│   ├── usbmux.cpp, plist.cpp   связь со службой Apple Mobile Device
│   ├── mdns.cpp                поиск iPad в сети (Bonjour)
│   ├── crypto.cpp              HMAC, ECDH P-256, AES-256-GCM, DPAPI, привязка
│   ├── pen_injector.cpp        виртуальное перо Windows Ink
│   ├── touch_injector.cpp      касания пальцев как сенсорный экран
│   ├── keys.cpp                сочетания клавиш
│   ├── video.cpp, capture.cpp, convert.cpp, encoder.cpp, cursor.cpp   видео
│   ├── vdisplay.cpp            второй монитор (Parsec VDD)
│   ├── lang.cpp                русский и английский: tr("…", "…"), язык Windows
│   └── monitors.cpp, tray_icon.cpp, log.cpp, net.cpp
├── ipad/
│   ├── build-ipa.sh, ComboPad-Info.plist
│   ├── screens.sh              снимки экранов в симуляторе (GitHub делает их сам)
│   └── ComboPad/
│       ├── PCLink.swift        сервер на порту 47800, Bonjour, защита Wi-Fi
│       ├── WiFiSecurity.swift  секрет в Keychain, привязка по коду, AES-GCM (CryptoKit)
│       ├── PairingView.swift   экран «Подключить ПК по Wi-Fi»: поиск, код, итог
│       ├── VideoPipe.swift     H.264 -> аппаратный декодер -> экран
│       ├── PenSurfaceView.swift Pencil, пальцы, радиальное меню, «мгновенный штрих», курсор
│       ├── RadialMenuView.swift, SidePanel.swift, Profiles.swift, ProfilesView.swift
│       ├── ContentView.swift, SettingsView.swift, OnboardingView.swift
│       ├── Brand.swift         цвета, логотип, карточки и кнопки ComboPad
│       ├── Language.swift      русский и английский: tr("…", "…"), перевод сообщений от ПК
│       └── Protocol.swift, Settings.swift, ComboPadApp.swift
├── setup/                      установщик (Go + WebView2, как у Nora), build.ps1 — сборка всего
└── tools/
    ├── fake_ipad.py            имитатор iPad (кабель, Wi-Fi, привязка по коду, mDNS, видео, монитор)
    └── make_icon.py            значки iPad, Windows и установщика
```

### Проверки без iPad
```
python tools/fake_ipad.py usbmux --refuse-first 2 --pair 10.255.255.1
ComboPad.exe --dry-run --usbmux-port 27016

python tools/fake_ipad.py wifi --mdns-port 5399 --video 3
ComboPad.exe --dry-run --test-pattern --usbmux-port 27019 --mdns-test-port 5399

python tools/fake_ipad.py wifi-wrong --mdns-port 5399      # чужой iPad — должен быть отвергнут
ComboPad.exe --forget-pairing                               # убрать тестовую привязку

python tools/fake_ipad.py wifi-pair --mdns-port 5399 --port 47811     # привязка по коду без кабеля
ComboPad.exe --dry-run --usbmux-port 27019 --mdns-test-port 5399 --device-port 47811 --pair-test-answer yes
# варианты: wifi-pair-bad (подмена числа), wifi-pair-cancel (отмена на iPad),
#           wifi-pair-reject + --pair-test-answer no (отказ на ПК)
```
`--dry-run` — программа ничего не вводит в Windows, только пишет в журнал, что сделала бы.

### Параметры `ComboPad.exe`
| Параметр | Что делает |
|---|---|
| `--minimized` | Не открывать окно при запуске (так запускает автозапуск) |
| `--console` | Журнал в консоли |
| `--dry-run` | Ничего не вводить в Windows, только журнал |
| `--tcp HOST[:PORT]` | Подключиться к iPad по сети вручную (с защитой) |
| `--invert-tilt-x`, `--invert-tilt-y` | Отразить наклон |
| `--feedback default\|indirect\|none` | Визуальный отклик Windows на перо |
| `--video-selftest N` | Проверка захвата и кодирования на N кадрах |
| `--vdd-check` | Состояние драйвера второго монитора и выбор режима — в журнал |
| `--forget-pairing` | Забыть привязку iPad для Wi-Fi |
| `--ui-shot FILE.png [--ui-page pen]` | Снимок окна программы в файл и выход |
| `--lang ru\|en` | Язык надписей на этот запуск (настройка не меняется) |
| `--usbmux-port`, `--device-port`, `--mdns-test-port`, `--insecure-tcp`, `--test-pattern`, `--exit-after`, `--vdd-modes`, `--pair-test-answer yes\|no` | Служебные, для проверок |

---

## English

ComboPad turns an iPad Pro with Apple Pencil Pro into a drawing tablet and a second monitor for Windows. Both apps can be switched to English: on the PC — ComboPad window → **App** → **Язык · Language** (or the tray icon menu); on the iPad — ⚙️ → **Язык · Language**. By default each follows the system language.

**Modes** (switch at the top of the iPad screen): **Monitor** — the iPad becomes a real second Windows screen; **Mirror** — the iPad shows a PC monitor and you draw on it; **Tablet** — like a Wacom, no picture on the iPad, lowest latency.

**Install on the PC** (Windows 10 1809+ / 11)
1. Download `ComboPad-Setup-1.4.0.exe` from [Releases](https://github.com/HellCaTkissU/ComboPad/releases/latest) and run it (no admin rights needed). If Windows SmartScreen warns you: **More info** → **Run anyway** (the app has no paid code signature).
2. For the cable connection install **iTunes from apple.com** (not from the Microsoft Store) — it brings the Apple Mobile Device service. Wi-Fi works without it.
3. For **Monitor** mode install the free **Parsec VDD** driver (`parsec-vdd-0.41.0.0.exe`); the ComboPad window → **Second monitor** has the link.
4. ComboPad updates itself from Releases; settings are kept.

**Install on the iPad**
1. Download `ComboPad.ipa` from [Releases](https://github.com/HellCaTkissU/ComboPad/releases/latest) (built by GitHub, no Mac needed).
2. Install it from Windows with **Sideloadly** over a cable, using your Apple ID. On the iPad, once: Settings → Privacy & Security → **Developer Mode** → on; Settings → General → **VPN & Device Management** → your Apple ID → Trust.
3. With a free Apple ID the signature lasts 7 days: install the same `.ipa` again with Sideloadly.

**Connect**: plug in the cable, or on the iPad tap **Connect the PC over Wi-Fi** and confirm the same 6-digit code on both devices. The Wi-Fi link is encrypted (AES-256-GCM).

**Drawing apps**: Krita — Settings → Configure Krita → Tablet settings → **Windows 8+ Pointer Input**; Clip Studio Paint — File → Preferences → Tablet → **TabletPC**; Photoshop works right away (Windows Ink).
