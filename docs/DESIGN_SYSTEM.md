# DesktopReplay — дизайн-система

Основа: Microsoft Fluent Design и структура настроек PowerToys. Интерфейс — нативное
техническое приложение Windows, не веб-страница и не SaaS-dashboard.

## 1. Принципы

- Функциональность важнее украшения: каждый контейнер, иконка и анимация должны объяснять
  поведение или состояние.
- Вертикальная навигация, горизонтальные строки настроек, минимум вложенных карточек.
- Один акцентный цвет на тему. Зелёный/жёлтый/красный — только статусы.
- Системная типографика Segoe UI Variable, fallback Segoe UI. Никаких веб-шрифтов.
- Информация не передаётся только цветом: добавляются текст и иконка.

## 2. Дизайн-токены

Реализованы в `src/presentation/ThemeManager.cpp` и доступны QML через
`themeManager.colors.<token>`. Жёстко прописывать цвета в компонентах запрещено.

| Токен | Dark | Light |
| --- | --- | --- |
| `windowBackground` | #202020 | #F3F3F3 |
| `navigationBackground` | #191919 | #EEEEEE |
| `surfaceBackground` | #2B2B2B | #FBFBFB |
| `elevatedSurface` | #303030 | #FFFFFF |
| `controlBackground` | #323232 | #FFFFFF |
| `controlHoverBackground` | #383838 | #E8E8E8 |
| `controlPressedBackground` | #292929 | #DEDEDE |
| `controlDisabledBackground` | #2A2A2A | #F0F0F0 |
| `borderColor` | #393939 | #D6D6D6 |
| `dividerColor` | #383838 | #E0E0E0 |
| `textPrimary` | #F5F5F5 | #1B1B1B |
| `textSecondary` | #B5B5B5 | #616161 |
| `textDisabled` | #777777 | #969696 |
| `accentColor` | #60CDFF | #0067C0 |
| `accentForeground` | #00344D | #FFFFFF |
| `accentHoverColor` | #7AD8FF | #1975C5 |
| `successColor` | #6CCB5F | #107C10 |
| `warningColor` | #F5C451 | #8A6100 |
| `errorColor` | #FF8A80 | #C42B1C |
| `focusOutline` | #60CDFF | #0067C0 |
| `overlayBackground` | #2B2B2B | #FFFFFF |
| `overlayTextPrimary` | #F5F5F5 | #1B1B1B |
| `overlayTextSecondary` | #B5B5B5 | #616161 |

`controlDisabledBackground` и `accentHoverColor` — производные значения, добавленные для полного
набора состояний; они не расширяют палитру новыми смысловыми цветами.

## 3. Типографика

| Роль | Размер | Насыщенность |
| --- | --- | --- |
| Заголовок страницы | 28 | DemiBold |
| Заголовок секции | 16–18 | DemiBold |
| Название параметра | 14 | Regular |
| Основной текст | 14 | Regular |
| Описание параметра | 12–13 | Regular |
| Дополнительная информация | 12 | Regular |
| Крупный показатель | 24–32 | DemiBold |

Табличные цифры — для счётчиков FPS, битрейта, длительности, памяти.

## 4. Геометрия

- Шаг отступов: 4 px; внутренние отступы 12–16 px; между секциями 16–24 px.
- Скругления: элементы управления 4 px, панели 6–8 px.
- Границы 1 px; кнопка 32–36 px; строка настроек 56–72 px.
- Иконки 16/20/24 px, Segoe Fluent Icons или собственные SVG в том же стиле.
- Стартовое окно 1000 × 720, минимум 760 × 540, навигация 220–240 px.

## 5. Компоненты

Планируемый набор (`ui/components`): `SettingsPage`, `SettingsGroup`, `SettingsRow`,
`ExpandableSettingsRow`, `NavigationItem`, `FluentButton`, `FluentToggleSwitch`, `FluentComboBox`,
`FluentSlider`, `FluentTextField`, `FluentNumberBox`, `HotkeyInput`, `StatusIndicator`,
`ProgressIndicator`, `InfoBar`, `ConfirmDialog`, `ReplayDurationPicker`, `NotificationToast`.

Этап 1 содержит локальные `ActionButton`, `SettingRow` и `Panel` внутри `ui/Main.qml`. При
построении полной дизайн-системы они переносятся в переиспользуемые компоненты без изменения
визуальных токенов.

## 6. Состояния

Обязательные состояния интерактивных элементов: default, hover, pressed, focused, disabled,
selected, loading, error. Фокус виден всегда (рамка `focusOutline`). Пустые состояния
предусматриваются для отсутствия роликов, пустого буфера, недоступного энкодера и аудиоустройств.

## 7. Анимации

Hover 80–120 мс, нажатие 60–100 мс, раскрытие 150–200 мс, переход страниц 100–180 мс,
уведомление 150–200 мс. Easing — естественный, без пружин и бесконечных движений. Учитывается
системная настройка уменьшения анимаций; в трее интерфейс не анимируется.

## 8. Запрещено

Градиентные фоны и акценты, neon/glassmorphism, Lucide как основной набор, эмодзи вместо иконок,
тени на каждом элементе, три одинаковые карточки, декоративные бейджи, фиктивные метрики,
маркетинговые заголовки, «Это не X, а Y», длинные тире в пользовательских текстах, чистый белый
фон в светлой теме.

## 9. Расширение тем

Новая тема = новый набор токенов + регистрация в `ThemeManager`. Страницы, компоненты и recording
pipeline при этом не меняются. Переключение темы происходит без перезапуска и без остановки
буфера.
