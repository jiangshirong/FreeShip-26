<a name="fs26-top"></a>

<p align="center"><a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <strong>Русский</strong></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/cover.webp" width="540" alt="FreeShip 26 — Открытая программа для проектирования и расчёта корпусов судов"></p>

<p align="center"><strong><a href="#fs26-install">Скачать и установить</a></strong> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest">Последний выпуск</a></p>

<p align="center"><a href="#fs26-appearance"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/views.png" width="16"/> <strong>Интерфейс</strong></a>   ·   <a href="#fs26-new"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/features.png" width="16"/> <strong>Новые возможности</strong></a>   ·   <a href="#fs26-fixes"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" width="16"/> <strong>Исправления</strong></a>   ·   <a href="#fs26-install"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/download.png" width="16"/> <strong>Установка</strong></a>   ·   <a href="#fs26-credits"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/credits.png" width="16"/> <strong>Благодарности</strong></a></p>

<details>
<summary>Читать текстовую версию</summary>

<!-- readme-text:begin -->

# <img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" alt="" width="20"> FreeShip 26

[English](README.md) · [简体中文](README.zh-CN.md) · **Русский**

**Открытая программа для проектирования и расчёта корпусов судов**

Редактируйте поверхность корпуса с помощью управляющей сетки, рассчитывайте гидростатику и остойчивость, выпускайте чертежи и файлы для изготовления по одной модели. FreeShip 26 сохраняет подход к моделированию и формат FBM из FREE!ship Plus и реализован на C++ и Qt 6.

**[Скачать и установить](#fs26-install)** · [Последний выпуск](https://github.com/jiangshirong/FreeShip-26/releases/latest)

[<img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16"> **Интерфейс**](#fs26-appearance) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16"> **Новые возможности**](#fs26-new) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16"> **Исправления**](#fs26-fixes) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16"> **Установка**](#fs26-install) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16"> **Благодарности**](#fs26-credits)

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> Как выглядит программа

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="Главное окно с четырьмя видами. Ортогональные проекции помогают проверять обводы, а перспектива показывает корпус целиком." width="900"></a>

*Главное окно с четырьмя видами. Ортогональные проекции помогают проверять обводы, а перспектива показывает корпус целиком.*

<a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="Теоретический чертёж. Бок, корпус и полуширота на одном листе." width="700"></a>

*Теоретический чертёж. Бок, корпус и полуширота на одном листе.*

<a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="Развёртка листов. Размещайте развёрнутые детали на плоскости и проверяйте их контуры." width="700"></a>

*Развёртка листов. Размещайте развёрнутые детали на плоскости и проверяйте их контуры.*

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> Что нового в FreeShip 26

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> Несколько моделей и сравнение в реальном времени

Переключайтесь между моделями корпусов на вкладках в одном окне и фильтруйте недавние проекты по папкам. При перетаскивании контрольной точки можно сравнивать исходные и изменённые сечения и кривые поверхности после подразделения. Для сравнения корпусов или поперечных сечений выберите файл FBM в качестве эталона.

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="Переключение между открытыми моделями корпусов в одном окне." width="750"></a>

*Переключение между открытыми моделями корпусов в одном окне.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="Сравнение поперечных сечений. Эталонное сечение и сечение текущей модели показаны вместе." width="800"></a>

*Сравнение поперечных сечений. Эталонное сечение и сечение текущей модели показаны вместе.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> Варианты загрузки и таблицы результатов

В одном файле FBM можно сохранить несколько вариантов загрузки. Задавайте постоянные грузы и степень заполнения цистерн, затем сравнивайте осадку, дифферент и плечи восстанавливающего момента (GZ). Экспортируйте результаты расчётов гидростатики и ходкости в Excel целиком или по выбранным ячейкам. Статьи нагрузки можно вставлять из электронной таблицы в вариант загрузки.

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="Рабочая область вариантов загрузки. Для полной загрузки показаны цистерны этого варианта и общие постоянные грузы." width="850"></a>

*Рабочая область вариантов загрузки. Для полной загрузки показаны цистерны этого варианта и общие постоянные грузы.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> Шаблоны шпангоутов и сборный стапель с пазами

Получайте шаблоны для изготовления, смещая контуры сечений внутрь на толщину обшивки. Для сборного стапеля можно подготовить поперечные детали и центральную продольную деталь с пазами. Выводите шаблоны в масштабе в PDF на нескольких листах A4 с метками совмещения или экспортируйте отдельные сечения в DXF.

<a href="FreeShip-Qt/docs/assets/readme/en/station-template.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-template.png" alt="Предпросмотр шаблона шпангоута с учётом толщины обшивки 6 мм." width="760"></a>

*Предпросмотр шаблона шпангоута с учётом толщины обшивки 6 мм.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" alt="Схема сборки шаблона из листов A4. Совмещайте листы по номерам и меткам." width="700"></a>

*Схема сборки шаблона из листов A4. Совмещайте листы по номерам и меткам.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> Оболочки корпусов для 3D-печати

Задайте длину готовой модели и толщину стенки, чтобы получить открытую сверху оболочку в формате STL. Программа сохраняет наружную поверхность корпуса, строит внутреннюю стенку и соединяет поверхности по верхней кромке борта. Экспортированный STL можно проверить в слайсере.

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" alt="Экспортированная оболочка STL. Длина готовой модели в этом примере составляет 250 мм." width="720"></a>

*Экспортированная оболочка STL. Длина готовой модели в этом примере составляет 250 мм.*

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" alt="Поперечное сечение той же модели STL с наружной и внутренней стенками и верхней кромкой борта." width="720"></a>

*Поперечное сечение той же модели STL с наружной и внутренней стенками и верхней кромкой борта.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> Режимы импорта OBJ

Сохраните исходную сетку, импортируйте её как управляющую сетку или аппроксимируйте её редактируемой поверхностью корпуса. Для аппроксимации можно задать максимально допустимое отклонение в проверяемых точках. Перед импортом распределите группы исходного файла по слоям.

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="Окно импорта OBJ. При аппроксимации поверхности корпуса можно задать допустимое отклонение в проверяемых точках." width="800"></a>

*Окно импорта OBJ. При аппроксимации поверхности корпуса можно задать допустимое отклонение в проверяемых точках.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> Аварийное восстановление и фоновые расчёты

После аварийного завершения сохранённые изменения можно вернуть из копии восстановления. Расчёты могут выполняться в фоне, их можно отменить. Для каждого задания внешний решатель использует отдельный каталог. Интерфейс доступен на 22 языках. Выберите первый и второй язык, чтобы переключаться между ними сочетанием клавиш.

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> Интеграция OpenFOAM в разработке

В рабочей сборке Windows откройте **Тяжёлые инструменты → OpenFOAM**, чтобы запустить расчёт, просмотреть сетку, поле течения в разные моменты времени и кривые нагрузок, а также сравнить два расчёта. Результаты расчёта сопротивления ещё проверяются по расчётной сетке и эталонным экспериментам.

<a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" alt="Рабочая сборка Windows. Кривые продольной силы и статистика за выбранный интервал для двух расчётов OpenFOAM." width="800"></a>

*Рабочая сборка Windows. Кривые продольной силы и статистика за выбранный интервал для двух расчётов OpenFOAM.*

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> Исправления ошибок исходной версии FreeShip

Под исходной версией здесь имеется в виду FREE!ship Plus in Lazarus на [коммите 1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641). Ниже приведены все 23 записи из каталога проблем исходной версии с описанием исправления и возможных последствий ошибки.

[Полный каталог исправлений](FreeShip-Qt/docs/upstream-fixes/catalog.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> Файлы проекта, изображения и отмена действий

#### После сбоя сохранения файл проекта мог остаться неполным

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Теперь программа целиком записывает проект во временный файл и только затем заменяет исходный.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При ошибке записи или замены по исходному пути могло не остаться полной копии проекта.

[Запись 01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

#### При открытии нечитаемого файла можно было потерять текущие изменения

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено преждевременное очищение текущей модели до проверки открываемого файла.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Попытка открыть повреждённый, усечённый или отсутствующий проект могла уничтожить несохранённые изменения текущей модели.

[Запись 02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

#### При остановке чтения или записи программа могла зависнуть

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены циклы чтения и записи, которые продолжали работу даже при отсутствии продвижения.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Программа могла ждать бесконечно, если чтение или запись файла останавливались.

[Запись 03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

#### Повреждённый FBM мог открыться с неверной геометрией

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Добавлены проверки длин записей, количества элементов и геометрических индексов внутри FBM.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При открытии повреждённого файла программа могла прервать работу или связать грани с неверными контрольными точками.

[Запись 04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

#### Ошибка перестроения могла блокировать обновление

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В старой ветке Lazarus исправили сброс признака занятости после ошибки перестроения. Версия Qt заменяет текущую модель после успешного перестроения новой геометрии.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Одного сбоя перестроения могло быть достаточно, чтобы последующее перестроение или отрисовка не выполнялись.

[Запись 08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

#### При загрузке могли отправляться уведомления до готовности модели

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В старой ветке Lazarus исправили запись признака загрузки в одноимённую локальную переменную. В версии Qt загрузка выполняется через отдельный механизм работы с документами.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Обработчики могли получить уведомление до завершения чтения модели и обратиться к ещё не готовой геометрии.

[Запись 09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

#### Отмена диалога могла лишить возможности повторить действие

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено удаление истории повтора до подтверждения новой операции.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — После отмены действия даже открытие и закрытие диалога преобразования Лакенби без применения могло лишить возможности повторить исходное действие.

[Запись 10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

#### Сбой при импорте фонового изображения JPEG

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Устранено обращение к уже освобождённому объекту при загрузке фонового изображения JPEG.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Импорт JPEG мог завершиться ошибкой и прервать операцию.

[Запись 14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

#### Некоторые старые модели FBM не открывались

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Добавлена поддержка подтверждённых старых схем хранения расчётных параметров. Если параметры недействительны, программа предлагает ввести их заново.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Некоторые старые примеры FBM из комплекта программы могли не открываться.

[Запись 17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17) · [Задача № 111 в исходном проекте](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

### <img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> Единицы измерения, гидростатика и остойчивость

#### Неверный пересчёт плотности и массового водоизмещения

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены пересчёт плотности в британские единицы и пересчёт массового водоизмещения в некоторых методах расчёта сопротивления.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При пересчёте 1,025 т/м³ значение плотности в британских единицах завышалось примерно на 1,60 %, а массовое водоизмещение могло пересчитываться как объём, что влияло на дальнейшие расчёты.

[Запись 05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

#### Сечения могли смещаться при смене системы единиц

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено сохранение прежних числовых значений координат сечений после пересчёта корпуса из метрических единиц в британские или наоборот.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Сечение на отметке 10 м могло переместиться на отметку 10 футов, поэтому последующие сечения строились в другом месте.

[Запись 06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

#### Поиск наибольшего погружённого поперечного сечения зависел от положения корпуса

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Поиск наибольшего погружённого поперечного сечения больше не зависит от начала координат или отображения шпангоутных линий.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При смещении корпуса от начала координат или скрытых линиях программа могла выбрать неверное сечение и исказить его площадь и связанные коэффициенты полноты.

[Запись 07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

#### Последняя строка таблицы гидростатики могла дублироваться

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлен повторный расчёт для конечной осадки в таблице гидростатики.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Например, при расчёте от 1 до 2 м с шагом 0,5 м таблица могла содержать две строки для 2 м.

[Запись 12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

#### Расчёт гидростатики мог неявно записывать файл

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Расчёт гидростатики больше не создаёт в рабочем каталоге вспомогательную таблицу с фиксированным именем.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Расчёт мог завершиться ошибкой в каталоге только для чтения или перезаписать существующий одноимённый файл.

[Запись 15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

#### Формирование отчёта могло изменить обводы корпуса или проигнорировать настройки

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено автоматическое выравнивание по основной линии, при котором перемещались только незаблокированные точки. Также исправлены сохранение температуры воды, нулевая вязкость при 30 °C и сохранение опорной координаты площади парусности.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Формирование отчёта могло изменить форму корпуса, а расчёт — использовать нулевую вязкость или параметры, отличные от введённых пользователем.

[Запись 18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

#### Ошибки интегрирования для корпусов с шахтами и многокорпусных судов

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены вычитание отверстий в сечениях, суммирование раздельных контуров и интегрирование моментов инерции площади.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — У корпусов со сквозными шахтами и многокорпусных судов могли неверно рассчитываться площадь ватерлинии, её моменты инерции и метацентрические характеристики.

[Запись 19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

#### В диаграмму GZ могли попадать точки с водоизмещением вне заданного значения

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В расчёте остойчивости при фиксированном водоизмещении точки, для которых заданное водоизмещение не достигнуто, теперь отмечаются и исключаются из диаграммы.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Такие точки могли повлиять на оценку угла заката диаграммы статической остойчивости и критерия погоды.

[Запись 23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246) · [Материалы воспроизведения](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> Внешние решатели, развёртка листов и экспорт

#### После сбоя внешнего решателя программа могла продолжить ожидание или чтение результатов

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Для внешних решателей добавлены тайм-ауты, сообщения об ошибках и отдельные каталоги заданий.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Программа могла ждать бесконечно или после ошибки начать чтение и принять результаты предыдущего запуска за новые.

[Запись 11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

#### При экспорте STL могли добавляться лишние зеркальные грани

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено игнорирование признака симметрии слоя при экспорте STL.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — У несимметричной детали или уже полностью смоделированного корпуса могли появиться лишние зеркальные грани, и результат экспорта отличался от проекта.

[Запись 13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

#### Ошибки развёртки листов и оценки вариантов

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены формула площади треугольника и метод оценки, который напрямую складывал погрешности длины и площади.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Даже плоский лист мог показывать ложную погрешность, а изменение единиц или масштаба могло привести к выбору другой развёртки для того же листа.

[Запись 16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

#### Ошибки XML и опорных координат при экспорте Archimedes HLL

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены экранирование XML, координаты марок осадки и пересчёт в метрические единицы в экспорте HLL.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Принимающая программа могла отклонить файл или прочитать неверные размеры и опорные координаты.

[Запись 20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

#### В экспорте PAM применялся обратный коэффициент перевода футов в метры

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлен коэффициент, применяемый при экспорте в PAM модели, заданной в британских единицах.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Один фут мог экспортироваться как примерно 3,28 м вместо 0,3048 м, существенно искажая координаты.

[Запись 21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

#### Разные единицы момента инерции в расчётах разгона и торможения

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Единицы момента инерции в интерфейсе RVRSSHIP согласованы с проверенным решателем.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Значение, введённое в т·м² согласно подписи, решатель воспринимал как кг·м². Из-за этого момент инерции мог быть в 1000 раз меньше требуемого и искажать результаты разгона и торможения.

[Запись 22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

## <img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="20"> Установка

### <img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" alt="" width="20"> Windows

Windows 10/11 · x64

[**Скачать установщик для Windows**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe)

1. Запустите скачанный файл `.exe` двойным щелчком, выберите язык и папку установки.
2. После установки запустите FreeShip 26 из меню «Пуск».

### <img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" alt="" width="20"> Linux

Flatpak · x86_64

[**Скачать Flatpak для Linux**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak) · [Инструкция по установке в Linux](FreeShip-Qt/docs/linux-install.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" alt="" width="20"> macOS

macOS 15 или новее

[**Скачать для Apple Silicon**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg) · [**Скачать для Intel**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg)

1. В меню «Об этом Mac» проверьте строку «Чип» или «Процессор» и выберите подходящий пакет.
2. Откройте файл `.dmg`, перетащите FreeShip 26 в папку «Программы» и запустите приложение из этой папки.

> <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> Пакеты пока не прошли нотариальное заверение Apple. Если macOS блокирует первый запуск, убедитесь, что файл загружен со страницы выпуска проекта, и следуйте инструкции Apple. [Инструкция Apple](https://support.apple.com/ru-ru/102445)

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> Благодарности

### Исходные проекты

Благодарим Martijn van Engeland за создание FREE!ship, Виктора Ф. Тимошенко (Timoshenko Victor F.) за разработку FREE!ship Plus и Марка Малаканова (Mark Malakanov) за перенос проекта на FPC/Lazarus. Благодарим также Tom за масштабируемые значки, Sönke J. Peters за улучшения и исправления и Greg Green за ShipCAD, который послужил образцом при реализации геометрических алгоритмов.

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="Список участников в английском окне «О программе» FreeShip 26." width="800"></a>

*Список участников в английском окне «О программе» FreeShip 26.*

---

FreeShip 26 распространяется по лицензии GPLv3 или более поздней версии. Для входящих в комплект внешних расчётных программ действуют отдельные условия распространения.

[Лицензия](COPYING) · [Авторство и источники](NOTICE.md) · [Внешние расчётные программы](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [К началу](#fs26-top)

<!-- readme-text:end -->

</details>

<a name="fs26-appearance"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/appearance.webp" width="540" alt="Как выглядит программа"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/interface-1.webp" width="540" alt="Главное окно с четырьмя видами. Ортогональные проекции помогают проверять обводы, а перспектива показывает корпус целиком."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png" title="Главное окно с четырьмя видами. Ортогональные проекции помогают проверять обводы, а перспектива показывает корпус целиком.">Открыть снимок в полном размере</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/interface-2.webp" width="540" alt="Теоретический чертёж. Бок, корпус и полуширота на одном листе."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" title="Теоретический чертёж. Бок, корпус и полуширота на одном листе.">Открыть снимок в полном размере</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/interface-3.webp" width="540" alt="Развёртка листов. Размещайте развёрнутые детали на плоскости и проверяйте их контуры."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/plates.png" title="Развёртка листов. Размещайте развёрнутые детали на плоскости и проверяйте их контуры.">Открыть снимок в полном размере</a></p>

<a name="fs26-new"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/new.webp" width="540" alt="Что нового в FreeShip 26"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-01.webp" width="540" alt="Несколько моделей и сравнение в реальном времени"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" title="Переключение между открытыми моделями корпусов в одном окне.">Открыть снимок в полном размере 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" title="Сравнение поперечных сечений. Эталонное сечение и сечение текущей модели показаны вместе.">Открыть снимок в полном размере 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-02.webp" width="540" alt="Варианты загрузки и таблицы результатов"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" title="Рабочая область вариантов загрузки. Для полной загрузки показаны цистерны этого варианта и общие постоянные грузы.">Открыть снимок в полном размере</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-03.webp" width="540" alt="Шаблоны шпангоутов и сборный стапель с пазами"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/station-template.png" title="Предпросмотр шаблона шпангоута с учётом толщины обшивки 6 мм.">Открыть снимок в полном размере 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" title="Схема сборки шаблона из листов A4. Совмещайте листы по номерам и меткам.">Открыть снимок в полном размере 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-04.webp" width="540" alt="Оболочки корпусов для 3D-печати"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" title="Экспортированная оболочка STL. Длина готовой модели в этом примере составляет 250 мм.">Открыть снимок в полном размере 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" title="Поперечное сечение той же модели STL с наружной и внутренней стенками и верхней кромкой борта.">Открыть снимок в полном размере 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-05.webp" width="540" alt="Режимы импорта OBJ"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png" title="Окно импорта OBJ. При аппроксимации поверхности корпуса можно задать допустимое отклонение в проверяемых точках.">Открыть снимок в полном размере</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-06.webp" width="540" alt="Аварийное восстановление и фоновые расчёты"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/feature-07.webp" width="540" alt="Интеграция OpenFOAM в разработке"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" title="Рабочая сборка Windows. Кривые продольной силы и статистика за выбранный интервал для двух расчётов OpenFOAM.">Открыть снимок в полном размере</a></p>

<a name="fs26-fixes"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fixes.webp" width="540" alt="Исправления ошибок исходной версии FreeShip"></p>

<p align="center"><a href="https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641">коммите 1de17e99</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md">Полный каталог исправлений</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-1-1.webp" width="540" alt="После сбоя сохранения файл проекта мог остаться неполным; При открытии нечитаемого файла можно было потерять текущие изменения"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u01">Запись 01</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u02">Запись 02</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-1-2.webp" width="540" alt="При остановке чтения или записи программа могла зависнуть; Повреждённый FBM мог открыться с неверной геометрией"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u03">Запись 03</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u04">Запись 04</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-1-3.webp" width="540" alt="Ошибка перестроения могла блокировать обновление; При загрузке могли отправляться уведомления до готовности модели"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u08">Запись 08</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u09">Запись 09</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-1-4.webp" width="540" alt="Отмена диалога могла лишить возможности повторить действие; Сбой при импорте фонового изображения JPEG"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u10">Запись 10</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u14">Запись 14</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-1-5.webp" width="540" alt="Некоторые старые модели FBM не открывались"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u17">Запись 17</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/issues/111">Задача № 111 в исходном проекте</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-2-1.webp" width="540" alt="Неверный пересчёт плотности и массового водоизмещения; Сечения могли смещаться при смене системы единиц"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u05">Запись 05</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u06">Запись 06</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-2-2.webp" width="540" alt="Поиск наибольшего погружённого поперечного сечения зависел от положения корпуса; Последняя строка таблицы гидростатики могла дублироваться"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u07">Запись 07</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u12">Запись 12</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-2-3.webp" width="540" alt="Расчёт гидростатики мог неявно записывать файл; Формирование отчёта могло изменить обводы корпуса или проигнорировать настройки"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u15">Запись 15</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u18">Запись 18</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-2-4.webp" width="540" alt="Ошибки интегрирования для корпусов с шахтами и многокорпусных судов; В диаграмму GZ могли попадать точки с водоизмещением вне заданного значения"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u19">Запись 19</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246">Запись 23</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u23">Материалы воспроизведения</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-3-1.webp" width="540" alt="После сбоя внешнего решателя программа могла продолжить ожидание или чтение результатов; При экспорте STL могли добавляться лишние зеркальные грани"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u11">Запись 11</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u13">Запись 13</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-3-2.webp" width="540" alt="Ошибки развёртки листов и оценки вариантов; Ошибки XML и опорных координат при экспорте Archimedes HLL"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u16">Запись 16</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u20">Запись 20</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/fix-3-3.webp" width="540" alt="В экспорте PAM применялся обратный коэффициент перевода футов в метры; Разные единицы момента инерции в расчётах разгона и торможения"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u21">Запись 21</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u22">Запись 22</a></p>

<a name="fs26-install"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/install.webp" width="540" alt="Установка"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/windows.webp" width="540" alt="Windows"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><strong>Скачать установщик для Windows</strong></a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/linux.webp" width="540" alt="Linux"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><strong>Скачать Flatpak для Linux</strong></a> · <a href="FreeShip-Qt/docs/linux-install.md">Инструкция по установке в Linux</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/macos.webp" width="540" alt="macOS"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg"><strong>Скачать для Apple Silicon</strong></a> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg"><strong>Скачать для Intel</strong></a> · <a href="https://support.apple.com/ru-ru/102445">Инструкция Apple</a></p>

<a name="fs26-credits"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/ru/credits.webp" width="540" alt="Благодарности"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/about.png" title="Список участников в английском окне «О программе» FreeShip 26.">Открыть снимок в полном размере</a> · <a href="COPYING">Лицензия</a> · <a href="NOTICE.md">Авторство и источники</a> · <a href="FreeShip-Qt/docs/CALCULATION-TOOLS.md">Внешние расчётные программы</a> · <a href="#fs26-top">К началу</a></p>
