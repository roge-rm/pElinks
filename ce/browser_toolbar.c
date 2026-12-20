#include "browser_toolbar.h"

#define ICON_WIDTH 13
#define ICON_HEIGHT 11

static const char icons[][ICON_HEIGHT][ICON_WIDTH + 1] = {
	{	/* Address */
		"....#####....",
		"...#..#..#...",
		"..#..#.#..#..",
		".#...#.#...#.",
		".#...#.#...#.",
		".###########.",
		".#...#.#...#.",
		".#...#.#...#.",
		"..#..#.#..#..",
		"...#..#..#...",
		"....#####...."
	},
	{	/* Back */
		"......#......",
		".....##......",
		"....###......",
		"...########..",
		"..#########..",
		".##########..",
		"..#########..",
		"...########..",
		"....###......",
		".....##......",
		"......#......"
	},
	{	/* Forward */
		"......#......",
		"......##.....",
		"......###....",
		"..########...",
		"..#########..",
		"..##########.",
		"..#########..",
		"..########...",
		"......###....",
		"......##.....",
		"......#......"
	},
	{	/* Reload */
		".....####..#.",
		"...##....###.",
		"..#.......##.",
		".##....#####.",
		".#...........",
		".#...........",
		".#.........#.",
		".##.......##.",
		"..#.......#..",
		"...##...##...",
		".....###....."
	},
	{	/* Go */
		"...........#.",
		".......#...#.",
		"........#..#.",
		".........#.#.",
		".###########.",
		".###########.",
		".........#.#.",
		"........#..#.",
		".......#...#.",
		"...........#.",
		"............."
	},
	{	/* Find */
		"...####......",
		"..#....#.....",
		".#......#....",
		".#......#....",
		".#......#....",
		".#......#....",
		"..#....###...",
		"...####.###..",
		".........###.",
		"..........##.",
		"............."
	},
	{	/* Bookmarks */
		"...#######...",
		"...#.....#...",
		"...#.###.#...",
		"...#.###.#...",
		"...#.....#...",
		"...#.###.#...",
		"...#.....#...",
		"...#..#..#...",
		"...#.#.#.#...",
		"...##...##...",
		"...#.....#..."
	},
	{	/* Stop */
		".............",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"..#########..",
		"............."
	},
	{	/* Open file */
		".............",
		".####........",
		".#...######..",
		".#........#..",
		".#..########.",
		".#..#......#.",
		".#.#......#..",
		".#.#......#..",
		".##......#...",
		".#########...",
		"............."
	},
	{	/* Connect */
		".#######.....",
		".#.....#.....",
		".#.....#.....",
		".#######.....",
		"...#.........",
		"..#######....",
		"........#....",
		".....#######.",
		".....#.....#.",
		".....#.#...#.",
		".....#######."
	},
	{	/* Browse menu */
		".............",
		".######......",
		".............",
		".######.####.",
		".........##..",
		".######......",
		".............",
		".######......",
		".............",
		".............",
		"............."
	},
	{	/* Close */
		".............",
		"..##.....##..",
		"...##...##...",
		"....#####....",
		".....###.....",
		".....###.....",
		"....#####....",
		"...##...##...",
		"..##.....##..",
		".............",
		"............."
	}
};

static void fill(HDC dc, HBRUSH brush, int left, int top, int right, int bottom)
{
	RECT rect;

	SetRect(&rect, left, top, right, bottom);
	FillRect(dc, &rect, brush);
}

static void focus_frame(HDC dc, HBRUSH brush, const RECT *rect)
{
	int x;
	int y;

	for (x = rect->left; x < rect->right; x += 2) {
		fill(dc, brush, x, rect->top, x + 1, rect->top + 1);
		fill(dc, brush, x, rect->bottom - 1, x + 1, rect->bottom);
	}
	for (y = rect->top + 2; y < rect->bottom - 1; y += 2) {
		fill(dc, brush, rect->left, y, rect->left + 1, y + 1);
		fill(dc, brush, rect->right - 1, y, rect->right, y + 1);
	}
}

static void draw_icon(HDC dc, HBRUSH brush, const RECT *bounds, enum ce_toolbar_icon icon,
		      int x, int y)
{
	int row;

	for (row = 0; row < ICON_HEIGHT; ++row) {
		const char *pixels = icons[icon][row];
		int column = 0;

		if (y + row < bounds->top || y + row >= bounds->bottom)
			continue;
		while (column < ICON_WIDTH) {
			int start;
			int left, right;

			while (column < ICON_WIDTH && pixels[column] == '.')
				++column;
			start = column;
			while (column < ICON_WIDTH && pixels[column] == '#')
				++column;
			if (start == column)
				break;
			left = x + start;
			right = x + column;
			if (left < bounds->left)
				left = bounds->left;
			if (right > bounds->right)
				right = bounds->right;
			if (left < right)
				fill(dc, brush, left, y + row, right, y + row + 1);
		}
	}
}

void ce_toolbar_draw(const DRAWITEMSTRUCT *item, enum ce_toolbar_icon icon)
{
	const RECT *rect = &item->rcItem;
	HDC dc = item->hDC;
	HBRUSH face = GetSysColorBrush(COLOR_BTNFACE);
	HBRUSH highlight = GetSysColorBrush(COLOR_BTNHIGHLIGHT);
	HBRUSH shadow = GetSysColorBrush(COLOR_BTNSHADOW);
	HBRUSH frame = GetSysColorBrush(COLOR_WINDOWFRAME);
	HBRUSH text = GetSysColorBrush(COLOR_BTNTEXT);
	int pressed = (item->itemState & ODS_SELECTED) != 0;
	int disabled = (item->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
	int width = rect->right - rect->left;
	int height = rect->bottom - rect->top;
	int x;
	int y;
	RECT inside;

	FillRect(dc, rect, frame);
	if (width < 5 || height < 5)
		return;
	fill(dc, pressed ? shadow : highlight, rect->left + 1, rect->top + 1,
	     rect->right - 1, rect->bottom - 1);
	fill(dc, pressed ? highlight : shadow, rect->left + 2, rect->top + 2,
	     rect->right - 1, rect->bottom - 1);
	SetRect(&inside, rect->left + 2, rect->top + 2, rect->right - 2, rect->bottom - 2);
	FillRect(dc, &inside, face);
	x = rect->left + (width - ICON_WIDTH) / 2 + pressed;
	y = rect->top + (height - ICON_HEIGHT) / 2 + pressed;
	if (disabled)
		draw_icon(dc, highlight, &inside, icon, x + 1, y + 1);
	draw_icon(dc, disabled ? shadow : text, &inside, icon, x, y);
	if (!disabled && (item->itemState & ODS_FOCUS) &&
	    width >= ICON_WIDTH + 6 && height >= ICON_HEIGHT + 6)
		focus_frame(dc, text, &inside);
}
