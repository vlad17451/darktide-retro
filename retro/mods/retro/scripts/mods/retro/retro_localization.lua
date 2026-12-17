return {
	mod_name = {
		en = "Retro",
		ru = "Ретро",
	},
	mod_description = {
		en = "Sliders and switches apply while this menu is open. Restart the game to change facet scope or HUD mode.",
		ru = "Ползунки и переключатели работают прямо в открытом меню. Для смены охвата граней и режима интерфейса перезапусти игру.",
	},
	facets = {
		en = "Facets",
		ru = "Грани",
	},
	facets_description = {
		en = "Flat faceted shading on characters and, with the scope set to everything, on scenery.",
		ru = "Плоские грани на персонажах, а при охвате «Всё» — и на окружении.",
	},
	facet_scope = {
		en = "Facet scope (after restart)",
		ru = "Охват граней (после перезапуска)",
	},
	facet_scope_characters = {
		en = "Characters",
		ru = "Персонажи",
	},
	facet_scope_all = {
		en = "Everything",
		ru = "Всё",
	},
	pixel_textures = {
		en = "Pixel textures",
		ru = "Pixel textures (Nearest Neighbor)",
	},
	pixel_effects = {
		en = "Pixel effects",
		ru = "Пиксельные эффекты",
	},
	pixel_effects_description = {
		en = "Coarse cells and screen-door dither for fire, smoke, blood, water and glass.",
		ru = "Крупные ячейки и растровый дизеринг для огня, дыма, крови, воды и стекла.",
	},
	fire_cell = {
		en = "Fire cell, px",
		ru = "Ячейка огня, пикс.",
	},
	fire_cell_description = {
		en = "Cell size of the lingering flame in screen pixels.",
		ru = "Размер ячейки горящего пламени в пикселях экрана.",
	},
	effect_cell = {
		en = "Effect cell, px",
		ru = "Ячейка эффектов, пикс.",
	},
	effect_cell_description = {
		en = "Cell size of smoke, spray, flashes and blood in screen pixels.",
		ru = "Размер ячейки дыма, брызг, вспышек и крови в пикселях экрана.",
	},
	water_cell = {
		en = "Water cell, px",
		ru = "Ячейка воды, пикс.",
	},
	water_cell_description = {
		en = "Cell size of water, puddles and glass in screen pixels.",
		ru = "Размер ячейки воды, луж и стекла в пикселях экрана.",
	},
	opacity_floor = {
		en = "Opacity floor, %%",
		ru = "Порог непрозрачности, %%",
	},
	opacity_floor_description = {
		en = "Effect cells with less coverage, or less brightness for glowing effects, are left out, so thin haze leaves no sparse grid.",
		ru = "Ячейки эффектов с меньшим покрытием, а у светящихся — с меньшей яркостью, не рисуются, чтобы тонкая дымка не оставляла редкую сетку.",
	},
	transparency_grid = {
		en = "Transparency grid",
		ru = "Сетка прозрачности",
	},
	transparency_grid_description = {
		en = "At 0%% the pixel blocks keep their normal transparency. At 50%% the grid is partly transparent. At 100%% the full grid is visible. Palette dither controls screen colours separately.",
		ru = "При 0%% у пиксельных блоков обычная прозрачность. При 50%% сетка полупрозрачная, при 100%% видна полностью. Палитровый дизеринг отдельно меняет цвета всего экрана.",
	},
	palette_dither = {
		en = "Palette dither",
		ru = "Палитровый дизеринг",
	},
	palette_dither_description = {
		en = "Maps the whole image to the palette with a Bayer pattern. Off restores the game's colours.",
		ru = "Переводит всё изображение в палитру с узором Байера. Выключение возвращает цвета игры.",
	},
	hud_mode = {
		en = "HUD (after restart)",
		ru = "Интерфейс (после перезапуска)",
	},
	hud_mode_description = {
		en = "Dithered: the HUD gets the pattern with the scene. Palette: HUD pixels snap to the palette without the pattern. Clean: the HUD stays as the game draws it; while a level loads it is dithered.",
		ru = "С дизерингом: интерфейс получает узор вместе со сценой. Палитра: пиксели интерфейса переходят в палитру без узора. Чистый: интерфейс остаётся как в игре; во время загрузки уровня он с дизерингом.",
	},
	hud_mode_dither = {
		en = "Dithered",
		ru = "С дизерингом",
	},
	hud_mode_palette = {
		en = "Palette",
		ru = "Палитра",
	},
	hud_mode_clean = {
		en = "Clean (dithered while loading)",
		ru = "Чистый (с дизерингом при загрузке)",
	},
}
