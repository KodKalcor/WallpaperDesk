[WallpaperDesk](../README.md)

# Обои из комплекта

В библиотеке нажмите **Добавить примеры**. Медиа останутся в папке `examples`, в библиотеку попадут ссылки на эти файлы. Все шесть примеров доступны под [MIT](../LICENSE).

| Обои | Формат | Создание |
| --- | --- | --- |
| Горное озеро | PNG, 1672 × 941 | ImageGen |
| Морской ветер | PNG, 1672 × 941 | ImageGen |
| Клёны под дождём | PNG, 1672 × 941 | ImageGen |
| Северное сияние | MP4, 1280 × 720, 24 кадра/с | Рисование неба, гор и отражений |
| Шёлковые нити | MP4, 1280 × 720, 24 кадра/с | Световые линии с периодическим движением |
| Закат в пустыне | MP4, 1280 × 720, 24 кадра/с | Слои дюн и частицы в тёплом свете |

## Генерация видео

Каждый ролик длится 10 секунд и содержит 240 кадров без звуковой дорожки. [Генератор на C23](../tools/motion.c) отрисовывает их с нуля. Для кодирования нужен FFmpeg с libx264. В PowerShell 7.4 или новее из корня настроенного проекта выполните команду ниже. Выберите пустой каталог вывода.

```powershell
.\tools\examples.ps1 -Build out\release -Output out\new-examples
```

## Иллюстрации

Для трёх PNG использован встроенный инструмент ImageGen. Ниже приведены исходные запросы. Размер в таблице соответствует сохранённым файлам.

<details>
<summary>Горное озеро</summary>

Use case: stylized-concept. A single premium atmospheric widescreen illustration for an original Windows desktop wallpaper collection, 2048x1152 16:9 horizontal edge to edge, no text, no mockup. A quiet remote wilderness after sunset. An elegant minimalist tiny A-frame cedar cabin with warmly glowing floor-to-ceiling amber windows on a dark pine-covered rocky peninsula at the mid-right, under just one huge mountain range of angular snow-capped peaks in the distance catching rose alpenglow. Glassy turquoise glacial lake reflecting the mountains, sky and cabin, tiny ripples and quiet mist. A few dark near-black pine trees framing the far left foreground. High up, a thin ivory crescent moon against a smooth cobalt to turquoise dusk gradient with a few stars and luminous pink peach wispy clouds along the horizon. Dramatic dark silhouettes and clean layered shapes at different scales, crisp and serene, modern travel print mixed with detailed cinematic digital matte painting, subtle paper grain. Deep midnight ink, petrol teal, peacock blue with warm coral and golden accents. Clean atmospheric negative space. No characters or vehicles, no brands, no letters, no watermark, no frame.

</details>

<details>
<summary>Морской ветер</summary>

Use case: stylized-concept. A lush hand-painted daytime panoramic wallpaper, 16:9 horizontal edge to edge, no text. Summer on an island: rhythmic rolling lime-green hills dotted with tiny white wildflowers and the white curling path to one tiny white lighthouse with a bright red roof, perched at one third from the left on a sweeping cliff above a vivid turquoise ocean. Sparkling sunlight on the waves. A long dark diagonal shadow of a cloud glides across the foreground. In the distance a few small blue islands, tiny white sails and an immense sculptural cumulus rising into a cobalt sky at the far right. Gorgeous delicate brushwork and loose gouache shapes, modern graphic plein-air landscape painting, tranquil airy atmosphere like a breezy holiday, bold composition readable at thumbnail size. Palette of rich leafy greens, bright cyan, white, warm yellow. No people, no writing, no logo, no borders, no mockup.

</details>

<details>
<summary>Клёны под дождём</summary>

Use case: stylized-concept. A single atmospheric 16:9 horizontal edge-to-edge digital wallpaper. Wide eye-level landscape of a quiet old Japanese hillside alley in late autumn during a gentle rain, the framing dark cedar eaves and wooden shopfronts on both sides dotted with a few glowing small round red paper lanterns. Close copper-red maple leaves arc in from top-left and ripple across the glistening stepping stones in the foreground. An ivory veil of mist in the middle distance behind a single gracefully silhouetted five-tier pagoda slightly right of center, layered cool dark forested hills. A few faint birds. Vibrant autumn vermilion and red ochre against muted slate teal, inky blue shadows and warm golden amber lights reflected as streaks on the street. Atmospheric, beautifully detailed hand-painted gouache, elegant cinematic background art, bold shapes and rich texture, sophisticated composition. Uninhabited. No characters, no readable signs, absolutely no writing, text or branding, no graphic border or UI.

</details>
