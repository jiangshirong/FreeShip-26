<a name="fs26-top"></a>

<p align="center"><a href="README.md">English</a> · <a href="README.zh-CN.md">简体中文</a> · <strong>Русский</strong></p>

<h1 align="center"><img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" width="30" alt=""> FreeShip 26</h1>

<p align="center"><strong>Свободная программа для проектирования и анализа корпусов судов</strong></p>

<p align="center">
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" width="16" alt=""> <strong>Windows x64</strong></a> &nbsp; · &nbsp;
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" width="16" alt=""> <strong>Linux Flatpak</strong></a> &nbsp; · &nbsp;
<a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" width="16" alt=""> <strong>macOS</strong></a>
</p>

<p align="center"><a href="#fs26-appearance"><img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16">&nbsp;<strong>Интерфейс</strong></a> · <a href="#fs26-new"><img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16">&nbsp;<strong>Новые функции</strong></a> · <a href="#fs26-fixes"><img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16">&nbsp;<strong>Исправления</strong></a> · <a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16">&nbsp;<strong>Установка</strong></a> · <a href="docs/BUILD.md"><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="16">&nbsp;<strong>Сборка из исходников</strong></a> · <a href="#fs26-credits"><img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16">&nbsp;<strong>Благодарности</strong></a></p>

<a name="fs26-appearance"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> Как выглядит программа

FreeShip 26 написан на C++ с использованием Qt 6 и сохраняет привычный для FREE!ship Plus подход к моделированию. Редактируйте контрольную сетку в трёх ортогональных проекциях и проверяйте форму корпуса в перспективе.

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="Главное окно с четырьмя видами. Ортогональные проекции помогают проверять обводы, а перспектива показывает корпус целиком." width="100%"></a>

| Теоретический чертёж | Развёртка обшивки |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="Теоретический чертёж. Бок, корпус и полуширота на одном листе." width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="Развёртка листов. Размещайте развёрнутые детали на плоскости и проверяйте их контуры." width="420"></a> |
| На одном листе показаны проекции «Бок», «Корпус» и «Полуширота». | Разместите развёртки листов на плоскости и проверьте их контуры. |

<a name="fs26-new"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> Что нового в FreeShip 26

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> Несколько моделей и сравнение в реальном времени

Переключайтесь между моделями корпусов на вкладках в одном окне и фильтруйте недавние проекты по папкам. При перетаскивании контрольной точки можно сравнивать исходные и изменённые сечения и кривые поверхности после подразделения. Для сравнения корпусов или поперечных сечений выберите файл FBM в качестве эталона.

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="Переключение между открытыми моделями корпусов в одном окне." width="750"></a>

*Переключение между открытыми моделями корпусов в одном окне.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="Сравнение поперечных сечений. Эталонное сечение и сечение текущей модели показаны вместе." width="800"></a>

*Сравнение поперечных сечений. Эталонное сечение и сечение текущей модели показаны вместе.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> Библиотека оборудования

Добавьте в модель дизельный двигатель, подвесной мотор, пост управления или кресло из библиотеки. Можно также импортировать модели OBJ или STL, указать изготовителя, модель, массу и положение центра тяжести и сохранить оборудование в локальной библиотеке для других проектов.

| Список оборудования | Свойства и 3D-модель судового кресла |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png" alt="Список оборудования" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png" alt="Свойства и 3D-модель судового кресла" width="420"></a> |

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> Платформы

Задайте начало и конец платформы по координатам или номерам шпангоутов, затем укажите высотную отметку. Платформу можно разместить на всю ширину корпуса, вдоль левого или правого борта либо произвольно. При перемещении платформы её контур сразу обрезается по обшивке. После ввода толщины листа и плотности материала программа пересчитает массу и положение центра тяжести.

<a href="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png"><img src="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png" alt="Параметры размещения и 3D-вид платформы правого борта" width="850"></a>

*Платформа правого борта проходит от шпангоута № 10 до шпангоута № 20. Ширина платформы 1,5 м, отметка по высоте 2 м.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> Варианты загрузки и таблицы результатов

В одном файле FBM можно сохранить несколько вариантов загрузки. Задавайте постоянные грузы и степень заполнения цистерн, затем сравнивайте осадку, дифферент и плечи восстанавливающего момента (GZ). Экспортируйте результаты расчётов гидростатики и ходкости в Excel целиком или по выбранным ячейкам. Статьи нагрузки можно вставлять из электронной таблицы в вариант загрузки.

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="Рабочая область вариантов загрузки. Для полной загрузки показаны цистерны этого варианта и общие постоянные грузы." width="850"></a>

*Рабочая область вариантов загрузки. Для полной загрузки показаны цистерны этого варианта и общие постоянные грузы.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> Интеграция с OpenFOAM

Выберите **Расчеты → OpenFOAM**, чтобы настроить расчёт для текущего корпуса. Постройте и проверьте сетку, затем смоделируйте вертикальную и килевую качку на тихой воде или на регулярном волнении. Модель активного диска позволяет оценить баланс между упором гребного винта и сопротивлением корпуса.

После расчёта можно просмотреть поле течения в динамике, получить данные вдоль линии или на плоскости и сравнить уровни воды, продольные силы и дифферентующие моменты в разных расчётах. Чтобы открыть сохранённые результаты, выберите **Меню → Открыть расчёт OpenFOAM**.

| Скорость потока в поперечном сечении (м/с) | Объёмная доля воды в поперечном сечении |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png" alt="Скорость потока в поперечном сечении (м/с)" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png" alt="Объёмная доля воды в поперечном сечении" width="420"></a> |

*Белым показано сечение корпуса. На правом рисунке красный цвет обозначает воду, синий — воздух.*

<a href="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png" alt="Распределение давления по поверхности корпуса (Па)" width="850"></a>

*Распределение давления по поверхности корпуса (Па).*

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> Режимы импорта OBJ

Сохраните исходную сетку, импортируйте её как управляющую сетку или аппроксимируйте её редактируемой поверхностью корпуса. Для аппроксимации можно задать максимально допустимое отклонение в проверяемых точках. Перед импортом распределите группы исходного файла по слоям.

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="Окно импорта OBJ. При аппроксимации поверхности корпуса можно задать допустимое отклонение в проверяемых точках." width="800"></a>

*Окно импорта OBJ. При аппроксимации поверхности корпуса можно задать допустимое отклонение в проверяемых точках.*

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

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> Аварийное восстановление и фоновые расчёты

После аварийного завершения сохранённые изменения можно вернуть из копии восстановления. Расчёты могут выполняться в фоне, их можно отменить. Для каждого задания внешний решатель использует отдельный каталог. Интерфейс доступен на 22 языках. Выберите первый и второй язык, чтобы переключаться между ними сочетанием клавиш.

<a name="fs26-fixes"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> Исправления ошибок исходной версии FreeShip

Под исходной версией здесь имеется в виду FREE!ship Plus in Lazarus на [коммите 1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641). Ниже приведены все 23 записи из каталога проблем исходной версии с описанием исправления и возможных последствий ошибки.

[Полный каталог исправлений](FreeShip-Qt/docs/upstream-fixes/catalog.md)

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> <strong>Файлы проекта, изображения и отмена действий</strong> · 9 исправлений</summary>

#### После сбоя сохранения файл проекта мог остаться неполным &nbsp;·&nbsp; [Запись&nbsp;01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Теперь программа целиком записывает проект во временный файл и только затем заменяет исходный.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При ошибке записи или замены по исходному пути могло не остаться полной копии проекта.

#### При открытии нечитаемого файла можно было потерять текущие изменения &nbsp;·&nbsp; [Запись&nbsp;02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено преждевременное очищение текущей модели до проверки открываемого файла.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Попытка открыть повреждённый, усечённый или отсутствующий проект могла уничтожить несохранённые изменения текущей модели.

#### При остановке чтения или записи программа могла зависнуть &nbsp;·&nbsp; [Запись&nbsp;03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены циклы чтения и записи, которые продолжали работу даже при отсутствии продвижения.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Программа могла ждать бесконечно, если чтение или запись файла останавливались.

#### Повреждённый FBM мог открыться с неверной геометрией &nbsp;·&nbsp; [Запись&nbsp;04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Добавлены проверки длин записей, количества элементов и геометрических индексов внутри FBM.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При открытии повреждённого файла программа могла прервать работу или связать грани с неверными контрольными точками.

#### Ошибка перестроения могла блокировать обновление &nbsp;·&nbsp; [Запись&nbsp;08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В старой ветке Lazarus исправили сброс признака занятости после ошибки перестроения. Версия Qt заменяет текущую модель после успешного перестроения новой геометрии.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Одного сбоя перестроения могло быть достаточно, чтобы последующее перестроение или отрисовка не выполнялись.

#### При загрузке могли отправляться уведомления до готовности модели &nbsp;·&nbsp; [Запись&nbsp;09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В старой ветке Lazarus исправили запись признака загрузки в одноимённую локальную переменную. В версии Qt загрузка выполняется через отдельный механизм работы с документами.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Обработчики могли получить уведомление до завершения чтения модели и обратиться к ещё не готовой геометрии.

#### Отмена диалога могла лишить возможности повторить действие &nbsp;·&nbsp; [Запись&nbsp;10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено удаление истории повтора до подтверждения новой операции.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — После отмены действия даже открытие и закрытие диалога преобразования Лакенби без применения могло лишить возможности повторить исходное действие.

#### Сбой при импорте фонового изображения JPEG &nbsp;·&nbsp; [Запись&nbsp;14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Устранено обращение к уже освобождённому объекту при загрузке фонового изображения JPEG.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Импорт JPEG мог завершиться ошибкой и прервать операцию.

#### Некоторые старые модели FBM не открывались &nbsp;·&nbsp; [Запись&nbsp;17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Добавлена поддержка подтверждённых старых схем хранения расчётных параметров. Если параметры недействительны, программа предлагает ввести их заново.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Некоторые старые примеры FBM из комплекта программы могли не открываться. · [Обсуждение № 111 в исходном проекте](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> <strong>Единицы измерения, гидростатика и остойчивость</strong> · 8 исправлений</summary>

#### Неверный пересчёт плотности и массового водоизмещения &nbsp;·&nbsp; [Запись&nbsp;05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены пересчёт плотности в британские единицы и пересчёт массового водоизмещения в некоторых методах расчёта сопротивления.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При пересчёте 1,025 т/м³ значение плотности в британских единицах завышалось примерно на 1,60 %, а массовое водоизмещение могло пересчитываться как объём, что влияло на дальнейшие расчёты.

#### Сечения могли смещаться при смене системы единиц &nbsp;·&nbsp; [Запись&nbsp;06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено сохранение прежних числовых значений координат сечений после пересчёта корпуса из метрических единиц в британские или наоборот.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Сечение на отметке 10 м могло переместиться на отметку 10 футов, поэтому последующие сечения строились в другом месте.

#### Поиск наибольшего погружённого поперечного сечения зависел от положения корпуса &nbsp;·&nbsp; [Запись&nbsp;07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Поиск наибольшего погружённого поперечного сечения больше не зависит от начала координат или отображения шпангоутных линий.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — При смещении корпуса от начала координат или скрытых линиях программа могла выбрать неверное сечение и исказить его площадь и связанные коэффициенты полноты.

#### Последняя строка таблицы гидростатики могла дублироваться &nbsp;·&nbsp; [Запись&nbsp;12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлен повторный расчёт для конечной осадки в таблице гидростатики.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Например, при расчёте от 1 до 2 м с шагом 0,5 м таблица могла содержать две строки для 2 м.

#### Расчёт гидростатики мог неявно записывать файл &nbsp;·&nbsp; [Запись&nbsp;15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Расчёт гидростатики больше не создаёт в рабочем каталоге вспомогательную таблицу с фиксированным именем.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Расчёт мог завершиться ошибкой в каталоге только для чтения или перезаписать существующий одноимённый файл.

#### Формирование отчёта могло изменить обводы корпуса или проигнорировать настройки &nbsp;·&nbsp; [Запись&nbsp;18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено автоматическое выравнивание по основной линии, при котором перемещались только незаблокированные точки. Также исправлены сохранение температуры воды, нулевая вязкость при 30 °C и сохранение опорной координаты площади парусности.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Формирование отчёта могло изменить форму корпуса, а расчёт — использовать нулевую вязкость или параметры, отличные от введённых пользователем.

#### Ошибки интегрирования для корпусов с шахтами и многокорпусных судов &nbsp;·&nbsp; [Запись&nbsp;19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены вычитание отверстий в сечениях, суммирование раздельных контуров и интегрирование моментов инерции площади.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — У корпусов со сквозными шахтами и многокорпусных судов могли неверно рассчитываться площадь ватерлинии, её моменты инерции и метацентрические характеристики.

#### В диаграмму GZ могли попадать точки с водоизмещением вне заданного значения &nbsp;·&nbsp; [Запись&nbsp;23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — В расчёте остойчивости при фиксированном водоизмещении точки, для которых заданное водоизмещение не достигнуто, теперь отмечаются и исключаются из диаграммы.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Такие точки могли повлиять на оценку угла заката диаграммы статической остойчивости и критерия погоды. · [Описание воспроизведения ошибки](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> <strong>Внешние решатели, развёртка листов и экспорт</strong> · 6 исправлений</summary>

#### После сбоя внешнего решателя программа могла продолжить ожидание или чтение результатов &nbsp;·&nbsp; [Запись&nbsp;11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Для внешних решателей добавлены тайм-ауты, сообщения об ошибках и отдельные каталоги заданий.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Программа могла ждать бесконечно или после ошибки начать чтение и принять результаты предыдущего запуска за новые.

#### При экспорте STL могли добавляться лишние зеркальные грани &nbsp;·&nbsp; [Запись&nbsp;13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлено игнорирование признака симметрии слоя при экспорте STL.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — У несимметричной детали или уже полностью смоделированного корпуса могли появиться лишние зеркальные грани, и результат экспорта отличался от проекта.

#### Ошибки развёртки листов и оценки вариантов &nbsp;·&nbsp; [Запись&nbsp;16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены формула площади треугольника и метод оценки, который напрямую складывал погрешности длины и площади.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Даже плоский лист мог показывать ложную погрешность, а изменение единиц или масштаба могло привести к выбору другой развёртки для того же листа.

#### Ошибки XML и опорных координат при экспорте Archimedes HLL &nbsp;·&nbsp; [Запись&nbsp;20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлены экранирование XML, координаты марок осадки и пересчёт в метрические единицы в экспорте HLL.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Принимающая программа могла отклонить файл или прочитать неверные размеры и опорные координаты.

#### В экспорте PAM применялся обратный коэффициент перевода футов в метры &nbsp;·&nbsp; [Запись&nbsp;21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Исправлен коэффициент, применяемый при экспорте в PAM модели, заданной в британских единицах.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Один фут мог экспортироваться как примерно 3,28 м вместо 0,3048 м, существенно искажая координаты.

#### Разные единицы момента инерции в расчётах разгона и торможения &nbsp;·&nbsp; [Запись&nbsp;22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Исправление** — Единицы момента инерции в интерфейсе RVRSSHIP согласованы с проверенным решателем.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Возможные последствия в исходной версии** — Значение, введённое в т·м² согласно подписи, решатель воспринимал как кг·м². Из-за этого момент инерции мог быть в 1000 раз меньше требуемого и искажать результаты разгона и торможения.

</details>

<a name="fs26-install"></a>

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

<a name="fs26-credits"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> Благодарности

Благодарим Martijn van Engeland за создание FREE!ship, Виктора Ф. Тимошенко (Timoshenko Victor F.) за разработку FREE!ship Plus и Марка Малаканова (Mark Malakanov) за перенос проекта на FPC/Lazarus. Благодарим также Tom за масштабируемые значки, Sönke J. Peters за улучшения и исправления и Greg Green за ShipCAD, который послужил образцом при реализации геометрических алгоритмов.

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="Список участников в английском окне «О программе» FreeShip 26." width="800"></a>

*Список участников в английском окне «О программе» FreeShip 26.*

---

FreeShip 26 распространяется по лицензии GPLv3 или более поздней версии. Для входящих в комплект внешних расчётных программ действуют отдельные условия распространения.

[Последний выпуск](https://github.com/jiangshirong/FreeShip-26/releases/latest) · [Лицензия](COPYING) · [Авторство и источники](NOTICE.md) · [Внешние расчётные программы](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [К началу](#fs26-top)
