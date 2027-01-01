/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * menu
 *   - configurable user interactive menu feature
 *
 * Copyright (C) 2004-2005, 2025-2027  Ling YE <leaflet@leafok.com>
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "bbs.h"
#include "bbs_cmd.h"
#include "bbs_cmd.h"
#include "common.h"
#include "io.h"
#include "log.h"
#include "menu.h"
#include "menu_proc.h"
#include "screen.h"
#include "section_list_display.h"
#include "shm_name.h"
#include "str_process.h"
#include "user_priv.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

enum _menu_constant_t
{
	MENU_SET_RESERVED_LENGTH = sizeof(int16_t) * 4,
};

// The layout itself decides how long the mapping is: fstat() reports a shared memory
// object rounded up to whole pages on macOS, which is longer than what was allocated.
static size_t menu_shm_size(void)
{
	return MENU_SET_RESERVED_LENGTH +
		   sizeof(MENU) * MAX_MENUS +
		   sizeof(MENU_ITEM) * MAX_MENUITEMS +
		   sizeof(MENU_SCREEN) * MAX_MENUS +
		   MAX_MENU_SCR_BUF_LENGTH * MAX_MENUS;
}

static const char MENU_CONF_DELIM_WITH_SPACE[] = " ,\t\r\n";
static const char MENU_CONF_DELIM_WITHOUT_SPACE[] = "\r\n";

MENU_SET bbs_menu;
MENU_SET top10_menu;

int load_menu(MENU_SET *p_menu_set, const char *conf_file)
{
	int fd;
	size_t size;
	void *p_shm;
	FILE *fin = NULL;
	int fin_line = 0;
	int ret = 0;
	char buffer[LINE_BUFFER_LEN];
	char temp[LINE_BUFFER_LEN];
	char *p = NULL;
	char *q = NULL;
	char *r = NULL;
	char *saveptr = NULL;
	MENU *p_menu = NULL;
	MENU_ITEM *p_menu_item = NULL;
	MENU_SCREEN *p_screen = NULL;
	MENU_ID menu_id;
	MENU_ITEM_ID menu_item_id;
	MENU_SCREEN_ID screen_id;
	char screen_name_variant[MAX_MENU_SCR_NAME_LENGTH + sizeof(MENU_SCREEN_VARIANT_SUFFIX)];
	int64_t screen_id_variant;

	if (p_menu_set == NULL || conf_file == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	// A set that still holds a mapping from an earlier load has to give it back first, or the
	// reset below orphans both the mapping and the shared memory object
	if (p_menu_set->p_reserved != NULL)
	{
		unload_menu(p_menu_set);
	}

	// Initialize the data structure
	memset(p_menu_set, 0, sizeof(*p_menu_set));

	// Use trie_dict to search menu_id by menu name
	p_menu_set->p_menu_name_dict = trie_dict_create();
	if (p_menu_set->p_menu_name_dict == NULL)
	{
		log_error("trie_dict_create() error");
		return -1;
	}

	// Use trie_dict to search screen_id by menu screen name
	p_menu_set->p_menu_screen_dict = trie_dict_create();
	if (p_menu_set->p_menu_screen_dict == NULL)
	{
		log_error("trie_dict_create() error");
		return -1;
	}

	if ((fin = fopen(conf_file, "r")) == NULL)
	{
		log_error("Open %s error: %d", conf_file, errno);
		return -2;
	}

	// Allocate shared memory
	size = menu_shm_size();

	shm_name_set(p_menu_set->shm_name, sizeof(p_menu_set->shm_name), "MENU_SHM", conf_file);

	if (shm_unlink(p_menu_set->shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", p_menu_set->shm_name, errno);
		ret = -2;
		goto cleanup;
	}

	if ((fd = shm_open(p_menu_set->shm_name, O_CREAT | O_EXCL | O_RDWR, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", p_menu_set->shm_name, errno);
		ret = -2;
		goto cleanup;
	}
	if (ftruncate(fd, (off_t)size) == -1)
	{
		log_error("ftruncate(size=%zu) error (%d)", size, errno);
		close(fd);
		ret = -2;
		goto cleanup;
	}

	p_shm = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0L);
	if (p_shm == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		ret = -2;
		goto cleanup;
	}

	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		ret = -1;
		goto cleanup;
	}

	p_menu_set->shm_size = size;
	p_menu_set->p_reserved = p_shm;

	p_menu_set->p_menu_pool = (char *)(p_menu_set->p_reserved) + MENU_SET_RESERVED_LENGTH;
	p_menu_set->p_menu_item_pool = (char *)(p_menu_set->p_menu_pool) + sizeof(MENU) * MAX_MENUS;
	p_menu_set->p_menu_screen_pool = (char *)(p_menu_set->p_menu_item_pool) + sizeof(MENU_ITEM) * MAX_MENUITEMS;
	p_menu_set->p_menu_screen_buf = (char *)(p_menu_set->p_menu_screen_pool) + sizeof(MENU_SCREEN) * MAX_MENUS;
	p_menu_set->p_menu_screen_buf_free = p_menu_set->p_menu_screen_buf;

	p_menu_set->menu_count = 0;
	p_menu_set->menu_item_count = 0;
	p_menu_set->menu_screen_count = 0;
	p_menu_set->choose_step = 0;
	p_menu_set->menu_id_path[0] = 0;
	p_menu_set->menu_item_pos[0] = 0;
	p_menu_set->allow_exit = 0;

	while (fgets(buffer, sizeof(buffer), fin))
	{
		fin_line++;

		p = strtok_r(buffer, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
		if (p == NULL) // Blank line
		{
			continue;
		}

		if (*p == '#' || *p == '\r' || *p == '\n') // Comment or blank line
		{
			continue;
		}

		if (*p == '%')
		{
			p++;

			if (strcmp(p, "menu") == 0) // BEGIN of sub-menu
			{
				if (p_menu != NULL)
				{
					log_error("Incomplete menu definition in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}

				if (p_menu_set->menu_count >= MAX_MENUS)
				{
					log_error("Menu count (%d) exceed limit (%d)", p_menu_set->menu_count, MAX_MENUS);
					ret = -3;
					goto cleanup;
				}
				menu_id = (MENU_ID)p_menu_set->menu_count;
				p_menu_set->menu_count++;

				p_menu = get_menu_by_id(p_menu_set, menu_id);

				p_menu->item_count = 0;
				p_menu->title.show = 0;
				p_menu->screen_show = 0;
				p_menu->page_item_limit = 0;
				p_menu->use_filter = 0;
				p_menu->filter_handler = NULL;

				q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
				if (q == NULL)
				{
					log_error("Error menu name in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}
				p = q;
				while (isalnum((unsigned char)*q) || *q == '_' || *q == '-')
				{
					q++;
				}
				if (*q != '\0')
				{
					log_error("Error menu name in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}

				if (q - p > sizeof(p_menu->name) - 1)
				{
					log_error("Too longer menu name in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}
				strncpy(p_menu->name, p, sizeof(p_menu->name) - 1);
				p_menu->name[sizeof(p_menu->name) - 1] = '\0';

				if (trie_dict_set(p_menu_set->p_menu_name_dict, p_menu->name, (int64_t)menu_id) != 1)
				{
					log_error("Error set menu dict [%s]", p_menu->name);
				}

				// Check syntax
				q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
				if (q != NULL)
				{
					log_error("Unknown extra content in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}

				while (fgets(buffer, sizeof(buffer), fin))
				{
					fin_line++;

					p = strtok_r(buffer, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
					if (p == NULL) // Blank line
					{
						continue;
					}

					if (*p == '#' || *p == '\r' || *p == '\n') // Comment or blank line
					{
						continue;
					}

					if (*p == '%') // END of sub-menu
					{
						p_menu = NULL;
						break;
					}
					else if (*p == '!' || *p == '@')
					{
						// BEGIN of menu item
						if (p_menu->item_count >= MAX_ITEMS_PER_MENU)
						{
							log_error("Menuitem count per menu (%d) exceed limit (%d)", p_menu->item_count, MAX_ITEMS_PER_MENU);
							ret = -1;
							goto cleanup;
						}
						if (p_menu_set->menu_item_count >= MAX_MENUITEMS)
						{
							log_error("Menuitem count (%d) exceed limit (%d)", p_menu_set->menu_item_count, MAX_MENUITEMS);
							ret = -3;
							goto cleanup;
						}
						menu_item_id = (MENU_ITEM_ID)p_menu_set->menu_item_count;
						p_menu_set->menu_item_count++;

						p_menu->items[p_menu->item_count] = menu_item_id;
						p_menu->item_count++;

						p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);

						p_menu_item->submenu = (*p == '!' ? 1 : 0);

						// Menu item action
						p++;
						if (strcmp(p, "..") == 0) // Return to parent menu
						{
							q = p + 2; // strlen("..")
						}
						else
						{
							q = p;
							while (isalnum((unsigned char)*q) || *q == '_' || *q == '-')
							{
								q++;
							}
							if (*q != '\0')
							{
								log_error("Error menu item action in menu config line %d", fin_line);
								ret = -1;
								goto cleanup;
							}
						}

						if (q - p > sizeof(p_menu_item->action) - 1)
						{
							log_error("Too longer menu action in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						strncpy(p_menu_item->action, p, sizeof(p_menu_item->action) - 1);
						p_menu_item->action[sizeof(p_menu_item->action) - 1] = '\0';

						// Menu item row
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu item row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu item row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu_item->row = (int16_t)atoi(p);

						// Menu item col
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu item col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu item col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu_item->col = (int16_t)atoi(p);

						// Menu item priv
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu item priv in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu item priv in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu_item->priv = atoi(p);

						// Menu item level
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu item level in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu item level in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu_item->level = atoi(p);

						// Menu item name
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL || *q != '\"')
						{
							log_error("Error menu item name in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						q++;
						p = q;
						while (*q != '\0' && *q != '\"')
						{
							if (*q == '\\')
							{
								r = q;
								while (*r != '\0')
								{
									*r = *(r + 1);
									r++;
								}
							}
							q++;
						}
						if (*q != '\"' || *(q + 1) != '\0')
						{
							log_error("Error menu item name in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						*q = '\0';

						if (q - p > sizeof(p_menu_item->name) - 1)
						{
							log_error("Too longer menu name in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						strncpy(p_menu_item->name, p, sizeof(p_menu_item->name) - 1);
						p_menu_item->name[sizeof(p_menu_item->name) - 1] = '\0';

						// Menu item text
						q = strtok_r(NULL, MENU_CONF_DELIM_WITHOUT_SPACE, &saveptr);
						if (q == NULL || (q = strchr(q, '\"')) == NULL)
						{
							log_error("Error menu item text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						q++;
						p = q;
						while (*q != '\0' && *q != '\"')
						{
							if (*q == '\\')
							{
								r = q;
								while (*r != '\0')
								{
									*r = *(r + 1);
									r++;
								}
							}
							q++;
						}
						if (*q != '\"')
						{
							log_error("Error menu item text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						*q = '\0';

						if (q - p > sizeof(p_menu_item->text) - 1)
						{
							log_error("Too longer menu item text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						strncpy(p_menu_item->text, p, sizeof(p_menu_item->text) - 1);
						p_menu_item->text[sizeof(p_menu_item->text) - 1] = '\0';

						// Check syntax
						q = strtok_r(q + 1, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q != NULL)
						{
							log_error("Unknown extra content in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
					}
					else if (strcmp(p, "title") == 0)
					{
						p_menu->title.show = 1;

						// Menu title row
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu title row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu title row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->title.row = (int16_t)atoi(p);

						// Menu title col
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu title col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu title col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->title.col = (int16_t)atoi(p);

						// Menu title text
						q = strtok_r(NULL, MENU_CONF_DELIM_WITHOUT_SPACE, &saveptr);
						if (q == NULL || (q = strchr(q, '\"')) == NULL)
						{
							log_error("Error menu title text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						q++;
						p = q;
						while (*q != '\0' && *q != '\"')
						{
							if (*q == '\\')
							{
								r = q;
								while (*r != '\0')
								{
									*r = *(r + 1);
									r++;
								}
							}
							q++;
						}
						if (*q != '\"')
						{
							log_error("Error menu title text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						*q = '\0';

						if (q - p > sizeof(p_menu->title.text) - 1)
						{
							log_error("Too longer menu title text in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						strncpy(p_menu->title.text, p, sizeof(p_menu->title.text) - 1);
						p_menu->title.text[sizeof(p_menu->title.text) - 1] = '\0';

						// Check syntax
						q = strtok_r(q + 1, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q != NULL)
						{
							log_error("Unknown extra content in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
					}
					else if (strcmp(p, "screen") == 0)
					{
						p_menu->screen_show = 1;

						// Menu screen row
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu screen row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu screen row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->screen_row = (int16_t)atoi(p);

						// Menu screen col
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu screen col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu screen col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->screen_col = (int16_t)atoi(p);

						// Menu screen name
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu screen name in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isalnum((unsigned char)*q) || *q == '_' || *q == '-')
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu screen name in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						strncpy(p_menu->screen_name, p, sizeof(p_menu->screen_name) - 1);
						p_menu->screen_name[sizeof(p_menu->screen_name) - 1] = '\0';

						// Check syntax
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q != NULL)
						{
							log_error("Unknown extra content in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
					}
					else if (strcmp(p, "page") == 0)
					{
						// Menu page row
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu page row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu page row in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->page_row = (int16_t)atoi(p);

						// Menu page col
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu page col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu page col in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->page_col = (int16_t)atoi(p);

						// Menu page item limit
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q == NULL)
						{
							log_error("Error menu page item limit in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p = q;
						while (isdigit((unsigned char)*q))
						{
							q++;
						}
						if (*q != '\0')
						{
							log_error("Error menu page item limit in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
						p_menu->page_item_limit = (int16_t)atoi(p);

						// Check syntax
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q != NULL)
						{
							log_error("Unknown extra content in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
					}
					else if (strcmp(p, "use_filter") == 0)
					{
						p_menu->use_filter = 1;

						// Check syntax
						q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
						if (q != NULL)
						{
							log_error("Unknown extra content in menu config line %d", fin_line);
							ret = -1;
							goto cleanup;
						}
					}
				}
			}
			else // BEGIN of menu screen
			{
				if (p_menu_set->menu_screen_count >= MAX_MENUS)
				{
					log_error("Menu screen count (%d) exceed limit (%d)", p_menu_set->menu_screen_count, MAX_MENUS);
					ret = -3;
					goto cleanup;
				}
				screen_id = (MENU_SCREEN_ID)p_menu_set->menu_screen_count;
				p_menu_set->menu_screen_count++;

				p_screen = get_menu_screen_by_id(p_menu_set, screen_id);

				q = p;
				while (isalnum((unsigned char)*q) || *q == '_' || *q == '-')
				{
					q++;
				}
				if (*q != '\0')
				{
					log_error("Error menu screen name in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}
				strncpy(p_screen->name, p, sizeof(p_screen->name) - 1);
				p_screen->name[sizeof(p_screen->name) - 1] = '\0';

				if (trie_dict_set(p_menu_set->p_menu_screen_dict, p_screen->name, (int64_t)screen_id) != 1)
				{
					log_error("Error set menu screen dict [%s]", p_screen->name);
				}

				// Check syntax
				q = strtok_r(NULL, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
				if (q != NULL)
				{
					log_error("Unknown extra content in menu config line %d", fin_line);
					ret = -1;
					goto cleanup;
				}

				p_screen->buf_offset = p_menu_set->p_menu_screen_buf_free - p_menu_set->p_menu_screen_buf;
				p_screen->buf_length = -1;

				// safety appending boundary
				q = p_menu_set->p_menu_screen_buf + MAX_MENU_SCR_BUF_LENGTH * MAX_MENUS - 1;

				while (fgets(buffer, sizeof(buffer), fin))
				{
					fin_line++;

					strncpy(temp, buffer, sizeof(temp) - 1); // Duplicate line for strtok_r
					temp[sizeof(temp) - 1] = '\0';
					p = strtok_r(temp, MENU_CONF_DELIM_WITH_SPACE, &saveptr);
					if (p != NULL && *p == '%') // END of menu screen
					{
						if (p_menu_set->p_menu_screen_buf_free + 1 > q)
						{
							log_error("Menu screen buffer depleted (%p + 1 > %p)",
									  (void *)(p_menu_set->p_menu_screen_buf_free), (void *)q);
							ret = -3;
							goto cleanup;
						}

						*(p_menu_set->p_menu_screen_buf_free) = '\0';
						p_menu_set->p_menu_screen_buf_free++;
						p_screen->buf_length = p_menu_set->p_menu_screen_buf_free - p_menu_set->p_menu_screen_buf - p_screen->buf_offset;
						break;
					}

					// Clear line
					if (p_menu_set->p_menu_screen_buf_free + strlen(CTRL_SEQ_CLR_LINE) > q)
					{
						log_error("Menu screen buffer depleted (%p + %zu > %p)",
								  (void *)(p_menu_set->p_menu_screen_buf_free), strlen(CTRL_SEQ_CLR_LINE), (void *)q);
						ret = -3;
						goto cleanup;
					}
					p_menu_set->p_menu_screen_buf_free = stpcpy(p_menu_set->p_menu_screen_buf_free, CTRL_SEQ_CLR_LINE);

					p = buffer;
					while (*p != '\0')
					{
						if (p_menu_set->p_menu_screen_buf_free + 2 > q)
						{
							log_error("Menu screen buffer depleted (%p + 2 > %p)",
									  (void *)(p_menu_set->p_menu_screen_buf_free), (void *)q);
							ret = -3;
							goto cleanup;
						}

						if (*p == '\n' && p > buffer && *(p - 1) != '\r')
						{
							*(p_menu_set->p_menu_screen_buf_free) = '\r';
							p_menu_set->p_menu_screen_buf_free++;
						}

						*(p_menu_set->p_menu_screen_buf_free) = *p;
						p++;
						p_menu_set->p_menu_screen_buf_free++;
					}
				}

				if (p_screen->buf_length == -1)
				{
					log_error("End of menu screen [%s] not found", p_screen->name);
				}
			}
		}
		else // Invalid prefix
		{
			log_error("Error in menu config line %d", fin_line);
			ret = -1;
			goto cleanup;
		}
	}
	fclose(fin);
	fin = NULL;

	for (menu_id = 0; menu_id < p_menu_set->menu_count; menu_id++)
	{
		p_menu = get_menu_by_id(p_menu_set, menu_id);

		if (trie_dict_get(p_menu_set->p_menu_screen_dict, p_menu->screen_name, (int64_t *)(&(p_menu->screen_id))) != 1)
		{
			log_error("Undefined menu screen [%s]", p_menu->screen_name);
			return -1;
		}

		// A variable-width client measures by East Asian width, so it draws the "_eaw" sibling of
		// the background when the config defines one; a menu without one keeps the base screen
		p_menu->screen_id_eaw = p_menu->screen_id;
		snprintf(screen_name_variant, sizeof(screen_name_variant), "%s%s",
				 p_menu->screen_name, MENU_SCREEN_VARIANT_SUFFIX);
		if (trie_dict_get(p_menu_set->p_menu_screen_dict, screen_name_variant, &screen_id_variant) == 1)
		{
			p_menu->screen_id_eaw = (MENU_SCREEN_ID)screen_id_variant;
		}

		// Set menu->filter_handler of each menu pointing to filter
		if (p_menu->use_filter == 1)
		{
			if ((p_menu->filter_handler = get_cmd_handler(p_menu->name)) == NULL)
			{
				log_error("Undefined menu filter handler [%s]", p_menu->name);
				return -1;
			}
		}
	}

	for (menu_item_id = 0; menu_item_id < p_menu_set->menu_item_count; menu_item_id++)
	{
		p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);

		// Set menu_item->action_cmd_handler of each menu item pointing to bbs_cmd
		if (p_menu_item->submenu == 0)
		{
			if ((p_menu_item->action_cmd_handler = get_cmd_handler(p_menu_item->action)) == NULL)
			{
				log_error("Undefined menu action cmd handler [%s]", p_menu_item->action);
				return -1;
			}
		}
		// Set menu_item->action_menu_id of each menu item pointing to a submenu to the menu_id of the corresponding submenu
		else if (strcmp(p_menu_item->action, "..") != 0)
		{
			if (trie_dict_get(p_menu_set->p_menu_name_dict, p_menu_item->action, (int64_t *)&menu_id) != 1)
			{
				log_error("Undefined sub menu id [%s]", p_menu_item->action);
				return -1;
			}
			p_menu_item->action_menu_id = menu_id;
		}
	}

	// Save status varaibles into reserved memory area
	*((int16_t *)p_menu_set->p_reserved) = p_menu_set->menu_count;
	*(((int16_t *)p_menu_set->p_reserved) + 1) = p_menu_set->menu_item_count;
	*(((int16_t *)p_menu_set->p_reserved) + 2) = p_menu_set->menu_screen_count;

	return 0;

cleanup:
	if (fin != NULL)
	{
		fclose(fin);
	}

	return ret;
}

int display_menu_cursor(MENU_SET *p_menu_set, int show)
{
	MENU_ID menu_id;
	MENU_ITEM_ID menu_item_id;
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	int16_t menu_item_pos;

	menu_id = p_menu_set->menu_id_path[p_menu_set->choose_step];
	p_menu = get_menu_by_id(p_menu_set, menu_id);
	if (p_menu == NULL)
	{
		log_error("get_menu_by_id(%" PRIu64 ") return NULL pointer", menu_id);
		return -1;
	}

	menu_item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	menu_item_id = p_menu->items[menu_item_pos];
	p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
	if (p_menu_item == NULL)
	{
		log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
		return -1;
	}

	moveto(p_menu_set->menu_item_r_row[menu_item_pos], p_menu_set->menu_item_r_col[menu_item_pos] - 2);
	outc(show ? '>' : ' ');

	return 0;
}

static int display_menu_current_page(MENU_SET *p_menu_set)
{
	int16_t row = 0;
	int16_t col = 0;
	MENU_ID menu_id;
	MENU_ITEM_ID menu_item_id;
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	int16_t menu_item_pos;
	int16_t page_id = 0;
	MENU_SCREEN *p_menu_screen;
	MENU_SCREEN_ID menu_screen_id;

	menu_id = p_menu_set->menu_id_path[p_menu_set->choose_step];
	p_menu = get_menu_by_id(p_menu_set, menu_id);
	if (p_menu == NULL)
	{
		log_error("get_menu_by_id(%" PRIu64 ") return NULL pointer", menu_id);
		return -1;
	}

	clrline(p_menu->page_row, p_menu->page_row + p_menu->page_item_limit - 1);

	if (p_menu->title.show)
	{
		if (p_menu->title.row == 0 && p_menu->title.col == 0)
		{
			show_top(p_menu->title.text, BBS_name, "");
		}
		else
		{
			moveto(p_menu->title.row, p_menu->title.col);
			prints("%s", p_menu->title.text);
		}
	}

	if (p_menu->screen_show)
	{
		menu_screen_id = (UTF8_fixed_width == 0 ? p_menu->screen_id_eaw : p_menu->screen_id);
		p_menu_screen = get_menu_screen_by_id(p_menu_set, menu_screen_id);
		if (p_menu_screen == NULL)
		{
			log_error("get_menu_screen_by_id(%" PRIu64 ") return NULL pointer", menu_screen_id);
			return -1;
		}

		row = p_menu->screen_row;
		col = p_menu->screen_col;

		moveto(row, col);
		prints("%s", p_menu_set->p_menu_screen_buf + p_menu_screen->buf_offset);
	}

	menu_item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	page_id = p_menu_set->menu_item_page_id[menu_item_pos];

	while (menu_item_pos >= 0)
	{
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			menu_item_pos++;
			break;
		}

		if (menu_item_pos == 0)
		{
			break;
		}

		menu_item_pos--;
	}

	for (; menu_item_pos < p_menu->item_count; menu_item_pos++)
	{
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			break;
		}

		menu_item_id = p_menu->items[menu_item_pos];
		p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);

		if (p_menu_set->menu_item_display[menu_item_pos] == 0)
		{
			continue;
		}

		row = p_menu_set->menu_item_r_row[menu_item_pos];
		col = p_menu_set->menu_item_r_col[menu_item_pos];

		moveto(row, col);
		prints("%s", p_menu_item->text);
	}

	return 0;
}

int display_menu(MENU_SET *p_menu_set)
{
	int16_t row = 0;
	int16_t col = 0;
	int menu_selectable = 0;
	MENU_ID menu_id;
	MENU_ITEM_ID menu_item_id;
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	int16_t menu_item_pos;
	int16_t page_id = 0;
	int page_item_count = 0;

	menu_id = p_menu_set->menu_id_path[p_menu_set->choose_step];
	p_menu = get_menu_by_id(p_menu_set, menu_id);
	if (p_menu == NULL)
	{
		log_error("get_menu_by_id(%" PRIu64 ") return NULL pointer", menu_id);
		if (p_menu_set->choose_step > 0)
		{
			p_menu_set->choose_step--;
			return REDRAW;
		}
		return EXITMENU;
	}

	if (p_menu->item_count <= 0) // empty menu
	{
		moveto(p_menu->screen_row, p_menu->screen_col);
		clrtoeol();
		prints("没有可选项");
		press_any_key();
		return -1;
	}

	menu_item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	menu_item_id = p_menu->items[menu_item_pos];
	p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
	if (p_menu_item == NULL)
	{
		log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
		return EXITMENU;
	}

	if (menu_item_pos > 0 &&
		!(p_menu->use_filter ? (p_menu->filter_handler((void *)p_menu_item) == 0)
							 : (checkpriv(&BBS_priv, 0, p_menu_item->priv) == 0 ||
								checklevel2(&BBS_priv, p_menu_item->level) == 0)))
	{
		menu_selectable = 1;
	}

	for (menu_item_pos = 0; menu_item_pos < p_menu->item_count; menu_item_pos++)
	{
		menu_item_id = p_menu->items[menu_item_pos];
		p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);

		if (p_menu_item->row != 0)
		{
			row = p_menu_item->row;
		}
		if (p_menu_item->col != 0)
		{
			col = p_menu_item->col;
		}

		p_menu_set->menu_item_page_id[menu_item_pos] = page_id;

		if (p_menu->use_filter ? (p_menu->filter_handler((void *)p_menu_item) == 0)
							   : (checkpriv(&BBS_priv, 0, p_menu_item->priv) == 0 ||
								  checklevel2(&BBS_priv, p_menu_item->level) == 0))
		{
			p_menu_set->menu_item_display[menu_item_pos] = 0;
			p_menu_set->menu_item_r_row[menu_item_pos] = 0;
			p_menu_set->menu_item_r_col[menu_item_pos] = 0;
		}
		else
		{
			p_menu_set->menu_item_display[menu_item_pos] = 1;

			if (!menu_selectable)
			{
				p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
				menu_selectable = 1;
			}

			p_menu_set->menu_item_r_row[menu_item_pos] = row;
			p_menu_set->menu_item_r_col[menu_item_pos] = col;

			row++;

			page_item_count++;
			if (p_menu->page_item_limit > 0 && page_item_count >= p_menu->page_item_limit)
			{
				page_id++;
				page_item_count = 0;
				row = p_menu->page_row;
				col = p_menu->page_col;
			}
		}
	}

	if (!menu_selectable)
	{
		moveto(p_menu->screen_row, p_menu->screen_col);
		clrtoeol();
		prints("没有可选项");
		press_any_key();
		return -1;
	}

	if (display_menu_current_page(p_menu_set) != 0)
	{
		return -1;
	}

	display_menu_cursor(p_menu_set, 1);

	return 0;
}

// Generated excerpt/announcement menus use these legacy screens and share the /, h and H keys
static int menu_allow_section_search(const MENU *p_menu)
{
	if (p_menu == NULL)
	{
		return 0;
	}

	return (strcmp(p_menu->screen_name, "S_EGROUP") == 0 ||
			strcmp(p_menu->screen_name, "S_EX_DIR") == 0);
}

int menu_control(MENU_SET *p_menu_set, int key)
{
	MENU_ID menu_id;
	MENU_ITEM_ID menu_item_id;
	MENU *p_menu;
	MENU_ITEM *p_menu_item;
	int16_t menu_item_pos;
	int16_t page_id;
	int steps;
	int require_page_change = 0;

	if (p_menu_set->menu_count == 0)
	{
		log_error("Empty menu set");
		return EXITBBS;
	}

	menu_id = p_menu_set->menu_id_path[p_menu_set->choose_step];
	p_menu = get_menu_by_id(p_menu_set, menu_id);
	if (p_menu == NULL)
	{
		log_error("get_menu_by_id(%" PRIu64 ") return NULL pointer", menu_id);
		if (p_menu_set->choose_step > 0)
		{
			p_menu_set->choose_step--;
			return REDRAW;
		}
		return EXITBBS;
	}

	if (p_menu->item_count == 0)
	{
		log_debug("Empty menu (%s)", p_menu->name);
		if (p_menu_set->choose_step > 0)
		{
			p_menu_set->choose_step--;
			return REDRAW;
		}
		return EXITBBS;
	}

	menu_item_pos = p_menu_set->menu_item_pos[p_menu_set->choose_step];
	page_id = p_menu_set->menu_item_page_id[menu_item_pos];

	menu_item_id = p_menu->items[menu_item_pos];
	p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
	if (p_menu_item == NULL)
	{
		log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
		p_menu_set->menu_item_pos[p_menu_set->choose_step] = 0;
		return REDRAW;
	}

	// / opens section search on the generated excerpt/announcement list screens
	if (key == '/' && menu_allow_section_search(p_menu))
	{
		if (section_list_search() < 0)
		{
			log_error("section_list_search() error");
		}
		return REDRAW;
	}

	// h opens help on the generated excerpt/announcement list screens
	if (key == 'h' && menu_allow_section_search(p_menu))
	{
		display_file(DATA_ARTICLE_HELP, 1);
		return REDRAW;
	}

	// H opens Top10 on the generated excerpt/announcement list screens
	if (key == 'H' && menu_allow_section_search(p_menu))
	{
		show_top10_menu(NULL);
		return REDRAW;
	}

	switch (key)
	{
	case CR:
	case KEY_RIGHT:
		if (p_menu_item->submenu)
		{
			if (strcmp(p_menu_item->action, "..") == 0)
			{
				return menu_control(p_menu_set, KEY_LEFT);
			}
			if (p_menu_set->choose_step >= MAX_MENU_DEPTH - 1)
			{
				// The path arrays keep one entry per level, so this level is the last one
				log_error("Menu [%s] is nested past %d levels", p_menu->name, MAX_MENU_DEPTH);
				return NOREDRAW;
			}
			p_menu_set->choose_step++;
			p_menu_set->menu_id_path[p_menu_set->choose_step] = p_menu_item->action_menu_id;
			p_menu_set->menu_item_pos[p_menu_set->choose_step] = 0;

			if (display_menu(p_menu_set) != 0)
			{
				return menu_control(p_menu_set, KEY_LEFT);
			}
		}
		else
		{
			return ((*(p_menu_item->action_cmd_handler))((void *)(p_menu_item->name)));
		}
		break;
	case KEY_ESC:
	case KEY_LEFT:
		if (p_menu_set->choose_step > 0)
		{
			p_menu_set->choose_step--;
			return REDRAW;
		}
		else
		{
			if (p_menu_set->allow_exit)
			{
				return EXITMENU;
			}

			display_menu_cursor(p_menu_set, 0);
			menu_item_pos = p_menu->item_count - 1;
			while (menu_item_pos >= 0)
			{
				menu_item_id = p_menu->items[menu_item_pos];
				p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
				if (p_menu_item == NULL)
				{
					log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
					return -1;
				}

				if (!p_menu_set->menu_item_display[menu_item_pos] || p_menu_item->priv != 0 || p_menu_item->level != 0)
				{
					menu_item_pos--;
				}
				else
				{
					break;
				}
			}

			if (menu_item_pos < 0)
			{
				// No item of this menu is both public and displayed, and the stored position
				// has to stay a valid index into the items of the menu
				menu_item_pos = 0;
			}

			p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
			display_menu_cursor(p_menu_set, 1);
		}
		break;
	case KEY_PGUP:
		require_page_change = 1;
	case KEY_UP:
		display_menu_cursor(p_menu_set, 0);
		// One full turn of the items is enough: a menu with nothing displayed would otherwise
		// wrap around for ever
		steps = p_menu->item_count;
		do
		{
			menu_item_pos--;
			if (menu_item_pos < 0)
			{
				menu_item_pos = p_menu->item_count - 1;
				require_page_change = 0;
			}
			menu_item_id = p_menu->items[menu_item_pos];
			p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
			if (p_menu_item == NULL)
			{
				log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
				return -1;
			}
			if (require_page_change && p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
			{
				require_page_change = 0;
			}
			if (!require_page_change && p_menu_set->menu_item_display[menu_item_pos])
			{
				break;
			}
		} while (--steps > 0);
		p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			display_menu_current_page(p_menu_set);
		}
		display_menu_cursor(p_menu_set, 1);
		break;
	case KEY_PGDN:
		require_page_change = 1;
	case KEY_DOWN:
		display_menu_cursor(p_menu_set, 0);
		// One full turn of the items is enough: a menu with nothing displayed would otherwise
		// wrap around for ever
		steps = p_menu->item_count;
		do
		{
			menu_item_pos++;
			if (menu_item_pos >= p_menu->item_count)
			{
				menu_item_pos = 0;
				require_page_change = 0;
			}
			menu_item_id = p_menu->items[menu_item_pos];
			p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
			if (p_menu_item == NULL)
			{
				log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
				return -1;
			}
			if (require_page_change && p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
			{
				require_page_change = 0;
			}
			if (!require_page_change && p_menu_set->menu_item_display[menu_item_pos])
			{
				break;
			}
		} while (--steps > 0);
		p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			display_menu_current_page(p_menu_set);
		}
		display_menu_cursor(p_menu_set, 1);
		break;
	case KEY_HOME:
		display_menu_cursor(p_menu_set, 0);
		menu_item_pos = 0;
		while (menu_item_pos < p_menu->item_count - 1)
		{
			menu_item_id = p_menu->items[menu_item_pos];
			p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
			if (p_menu_item == NULL)
			{
				log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
				return -1;
			}

			if (p_menu_set->menu_item_display[menu_item_pos])
			{
				break;
			}

			menu_item_pos++;
		}
		p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			display_menu_current_page(p_menu_set);
		}
		display_menu_cursor(p_menu_set, 1);
		break;
	case KEY_END:
		display_menu_cursor(p_menu_set, 0);
		menu_item_pos = p_menu->item_count - 1;
		while (menu_item_pos > 0)
		{
			menu_item_id = p_menu->items[menu_item_pos];
			p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
			if (p_menu_item == NULL)
			{
				log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
				return -1;
			}

			if (p_menu_set->menu_item_display[menu_item_pos])
			{
				break;
			}

			menu_item_pos--;
		}
		p_menu_set->menu_item_pos[p_menu_set->choose_step] = menu_item_pos;
		if (p_menu_set->menu_item_page_id[menu_item_pos] != page_id)
		{
			display_menu_current_page(p_menu_set);
		}
		display_menu_cursor(p_menu_set, 1);
		break;
	default:
		// A hot key is one printable ASCII character, and the extended key codes are far past
		// the range the ctype tables cover
		if (key >= 32 && key <= 126 && isalnum(key))
		{
			// Prefer an exact-case hot key so menus mixing A-Z and a-z pairs (bbs_net) stay distinct
			int pass;
			int16_t match = -1;

			for (pass = 0; pass < 2 && match < 0; pass++)
			{
				for (menu_item_pos = 0; menu_item_pos < p_menu->item_count; menu_item_pos++)
				{
					menu_item_id = p_menu->items[menu_item_pos];
					p_menu_item = get_menu_item_by_id(p_menu_set, menu_item_id);
					if (p_menu_item == NULL)
					{
						log_error("get_menu_item_by_id(%" PRIu64 ") return NULL pointer", menu_item_id);
						return -1;
					}

					if (!p_menu_set->menu_item_display[menu_item_pos])
					{
						continue;
					}

					if (pass == 0 ? key == (unsigned char)p_menu_item->name[0]
								  : toupper(key) == toupper((unsigned char)p_menu_item->name[0]))
					{
						match = menu_item_pos;
						break;
					}
				}
			}

			if (match >= 0)
			{
				display_menu_cursor(p_menu_set, 0);
				p_menu_set->menu_item_pos[p_menu_set->choose_step] = match;
				if (p_menu_set->menu_item_page_id[match] != page_id)
				{
					display_menu_current_page(p_menu_set);
				}
				display_menu_cursor(p_menu_set, 1);
			}
		}
		break;
	}

	return NOREDRAW;
}

int unload_menu(MENU_SET *p_menu_set)
{
	if (p_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_menu_set->p_menu_name_dict != NULL)
	{
		trie_dict_destroy(p_menu_set->p_menu_name_dict);
		p_menu_set->p_menu_name_dict = NULL;
	}

	if (p_menu_set->p_menu_screen_dict != NULL)
	{
		trie_dict_destroy(p_menu_set->p_menu_screen_dict);
		p_menu_set->p_menu_screen_dict = NULL;
	}

	detach_menu_shm(p_menu_set);

	if (shm_unlink(p_menu_set->shm_name) == -1 && errno != ENOENT)
	{
		log_error("shm_unlink(%s) error (%d)", p_menu_set->shm_name, errno);
		return -2;
	}

	return 0;
}

int get_menu_shm_readonly(MENU_SET *p_menu_set)
{
	int fd;
	void *p_shm;
	struct stat sb;
	size_t size;

	if (p_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if ((fd = shm_open(p_menu_set->shm_name, O_RDONLY, 0600)) == -1)
	{
		log_error("shm_open(%s) error (%d)", p_menu_set->shm_name, errno);
		return -2;
	}

	if (fstat(fd, &sb) < 0)
	{
		log_error("fstat(fd) error (%d)", errno);
		close(fd);
		return -2;
	}

	size = menu_shm_size();
	if ((size_t)sb.st_size < size)
	{
		log_error("shared memory(%s) size(%lld) error: less than %zu", p_menu_set->shm_name, (long long)sb.st_size, size);
		close(fd);
		return -2;
	}

	p_shm = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0L);
	if (p_shm == MAP_FAILED)
	{
		log_error("mmap() error (%d)", errno);
		close(fd);
		return -2;
	}

	if (close(fd) < 0)
	{
		log_error("close(fd) error (%d)", errno);
		return -1;
	}

	p_menu_set->shm_size = size;
	p_menu_set->p_reserved = p_shm;

	p_menu_set->p_menu_pool = (char *)(p_menu_set->p_reserved) + MENU_SET_RESERVED_LENGTH;
	p_menu_set->p_menu_item_pool = (char *)(p_menu_set->p_menu_pool) + sizeof(MENU) * MAX_MENUS;
	p_menu_set->p_menu_screen_pool = (char *)(p_menu_set->p_menu_item_pool) + sizeof(MENU_ITEM) * MAX_MENUITEMS;
	p_menu_set->p_menu_screen_buf = (char *)(p_menu_set->p_menu_screen_pool) + sizeof(MENU_SCREEN) * MAX_MENUS;
	p_menu_set->p_menu_screen_buf_free = p_menu_set->p_menu_screen_buf;

	p_menu_set->choose_step = 0;
	p_menu_set->menu_id_path[0] = 0;
	p_menu_set->menu_item_pos[0] = 0;

	return 0;
}

int set_menu_shm_readonly(MENU_SET *p_menu_set)
{
	if (p_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	if (p_menu_set->p_reserved != NULL && mprotect(p_menu_set->p_reserved, p_menu_set->shm_size, PROT_READ) < 0)
	{
		log_error("mprotect() error (%d)", errno);
		return -2;
	}

	return 0;
}

int detach_menu_shm(MENU_SET *p_menu_set)
{
	if (p_menu_set == NULL)
	{
		log_error("NULL pointer error");
		return -1;
	}

	p_menu_set->menu_count = 0;
	p_menu_set->menu_item_count = 0;
	p_menu_set->menu_screen_count = 0;
	p_menu_set->choose_step = 0;

	p_menu_set->p_menu_pool = NULL;
	p_menu_set->p_menu_item_pool = NULL;
	p_menu_set->p_menu_screen_pool = NULL;
	p_menu_set->p_menu_screen_buf = NULL;
	p_menu_set->p_menu_screen_buf_free = NULL;

	p_menu_set->p_menu_name_dict = NULL;
	p_menu_set->p_menu_screen_dict = NULL;

	if (p_menu_set->p_reserved != NULL && munmap(p_menu_set->p_reserved, p_menu_set->shm_size) < 0)
	{
		log_error("munmap() error (%d)", errno);
		return -2;
	}

	p_menu_set->p_reserved = NULL;

	return 0;
}
