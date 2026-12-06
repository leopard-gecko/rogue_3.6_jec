/*
 * Contains functions for dealing with things like
 * potions and scrolls
 *
 * @(#)things.c	3.37 (Berkeley) 6/15/81
 */

#include <curses.h>
#include <ctype.h>
#include "rogue.h"

#define PRBUF_REMAIN(ptr) (sizeof(prbuf) - (size_t)((ptr) - prbuf))

static void
prbuf_append(const char *s)
{
    char *pb = &prbuf[strlen(prbuf)];

    if (pb < prbuf + sizeof(prbuf))
	snprintf(pb, PRBUF_REMAIN(pb), "%s", s);
}

static void
prbuf_appendf(const char *fmt, ...)
{
    va_list ap;
    char *pb = &prbuf[strlen(prbuf)];

    if (pb >= prbuf + sizeof(prbuf))
	return;
    va_start(ap, fmt);
    vsnprintf(pb, PRBUF_REMAIN(pb), fmt, ap);
    va_end(ap);
}

/*
 * inv_name:
 *	return the name of something as it would appear in an
 *	inventory.
 */
static char * inv_name_en(struct object *obj, bool drop)
{
    prbuf[0] = '\0';

    switch(obj->o_type)
    {
	when SCROLL:
	    if (obj->o_count == 1)
		snprintf(prbuf, sizeof(prbuf), "A scroll ");
	    else
		snprintf(prbuf, sizeof(prbuf), "%d scrolls ", obj->o_count);
	    if (s_know[obj->o_which])
		prbuf_appendf("of %s", s_magic[obj->o_which].mi_name);
	    else if (s_guess[obj->o_which])
		prbuf_appendf("called %s", s_guess[obj->o_which]);
	    else
		prbuf_appendf("titled '%s'", s_names[obj->o_which]);
        when POTION:
	    if (p_know[obj->o_which])
	    {
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "A potion ");
		else
		    snprintf(prbuf, sizeof(prbuf), "%d potions ", obj->o_count);
		prbuf_appendf("of %s(%s)", p_magic[obj->o_which].mi_name,
		    p_colors[obj->o_which]);
	    }
	    else if (p_guess[obj->o_which])
	    {
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "A potion ");
		else
		    snprintf(prbuf, sizeof(prbuf), "%d potions ", obj->o_count);
		prbuf_appendf("called %s(%s)", p_guess[obj->o_which],
		    p_colors[obj->o_which]);
	    }
	    else if (obj->o_count == 1)
		snprintf(prbuf, sizeof(prbuf), "A%s %s potion",
		    vowelstr(p_colors[obj->o_which]),
		    p_colors[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%d %s potions", obj->o_count,
		    p_colors[obj->o_which]);
	when FOOD:
	    if (obj->o_which == 1)
	    {
		if (obj->o_count == 1)
		{
		    prbuf_appendf("A%s ", vowelstr(fruit));
		    prbuf_append(fruit);
		}
		else
		{
		    prbuf_appendf("%d ", obj->o_count);
		    prbuf_append(fruit);
		    prbuf_append("s");
		}
	    }
	    else
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "Some food");
		else
		    snprintf(prbuf, sizeof(prbuf), "%d rations of food", obj->o_count);
	when WEAPON:
	    if (obj->o_count > 1)
		snprintf(prbuf, sizeof(prbuf), "%d ", obj->o_count);
	    else
		snprintf(prbuf, sizeof(prbuf), "A ");
	    if (obj->o_flags & ISKNOW)
		prbuf_appendf("%s %s", num(obj->o_hplus, obj->o_dplus),
		    w_names[obj->o_which]);
	    else
		prbuf_appendf("%s", w_names[obj->o_which]);
	    if (obj->o_count > 1)
		prbuf_append("s");
	when ARMOR:
	    if (obj->o_flags & ISKNOW)
		snprintf(prbuf, sizeof(prbuf), "%s %s",
		    num(a_class[obj->o_which] - obj->o_ac, 0),
		    a_names[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%s", a_names[obj->o_which]);
	when AMULET:
	    snprintf(prbuf, sizeof(prbuf), "The Amulet of Yendor");
	when STICK:
	    if (ws_know[obj->o_which])
	    {
		snprintf(prbuf, sizeof(prbuf), "A %s ", ws_type[obj->o_which]);
		prbuf_appendf("of %s%s(%s)", ws_magic[obj->o_which].mi_name,
		    charge_str(obj), ws_made[obj->o_which]);
	    }
	    else if (ws_guess[obj->o_which])
	    {
		snprintf(prbuf, sizeof(prbuf), "A %s ", ws_type[obj->o_which]);
		prbuf_appendf("called %s(%s)", ws_guess[obj->o_which],
		    ws_made[obj->o_which]);
	    }
	    else
		snprintf(prbuf, sizeof(prbuf), "A %s %s", ws_made[obj->o_which],
		    ws_type[obj->o_which]);
        when RING:
	    if (r_know[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "A%s ring of %s(%s)", ring_num(obj),
		    r_magic[obj->o_which].mi_name, r_stones[obj->o_which]);
	    else if (r_guess[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "A ring called %s(%s)",
		    r_guess[obj->o_which], r_stones[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "A%s %s ring", vowelstr(r_stones[obj->o_which]),
		    r_stones[obj->o_which]);
	otherwise:
	    debug(JSTR("変なものを拾った。", "Picked up something funny"));
	    snprintf(prbuf, sizeof(prbuf), "Something bizarre %s", unctrl(obj->o_type));
    }
    if (obj == cur_armor)
	prbuf_append(" (being worn)");
    if (obj == cur_weapon)
	prbuf_append(" (weapon in hand)");
    if (obj == cur_ring[LEFT])
	prbuf_append(" (on left hand)");
    else if (obj == cur_ring[RIGHT])
	prbuf_append(" (on right hand)");
    if (drop && isupper((unsigned char)prbuf[0]))
	prbuf[0] = tolower((unsigned char)prbuf[0]);
    else if (!drop && islower((unsigned char)*prbuf))
	*prbuf = toupper((unsigned char)*prbuf);
    /* The original 3.6 inventory names end with a period only when !drop. */
    if (!drop)
	prbuf_append(".");
    return prbuf;
}

static char *
inv_name_ja(struct object *obj, bool drop)
{
    register char *pb;

    (void) drop;
    prbuf[0] = '\0';

    switch(obj->o_type)
    {
	when SCROLL:
	    if (obj->o_count == 1)
		snprintf(prbuf, sizeof(prbuf), "%s", "");
	    else
		snprintf(prbuf, sizeof(prbuf), "%dつの", obj->o_count);
	    pb = &prbuf[strlen(prbuf)];
	    if (s_know[obj->o_which])
		snprintf(pb, PRBUF_REMAIN(pb), "%s巻き物",
		    s_magic[obj->o_which].mi_name);
	    else if (s_guess[obj->o_which])
		snprintf(pb, PRBUF_REMAIN(pb), "『%s』と呼ぶ巻き物",
		    s_guess[obj->o_which]);
	    else
	    {
		/* Preserve the complete syllable sequence in the game state.
		 * Shorten only the Japanese inventory label by whole syllables;
		 * leave space for the list letter, suffix, and right margin. */
		char shown[256];
		int available = ROGUE_SCREEN_COLS - 1 - 3 -
		    rogue_display_width(prbuf) -
		    rogue_display_width("「」という巻き物");
		jrogue_scroll_title_display(obj->o_which, available,
					    shown, sizeof shown);
		snprintf(pb, PRBUF_REMAIN(pb), "「%s」という巻き物", shown);
	    }
	when POTION:
	    if (p_know[obj->o_which])
	    {
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "%s水薬（%s）",
			p_magic[obj->o_which].mi_name, p_colors[obj->o_which]);
		else
		    snprintf(prbuf, sizeof(prbuf), "%d個の%s水薬（%s）",
			obj->o_count, p_magic[obj->o_which].mi_name,
			p_colors[obj->o_which]);
	    }
	    else if (p_guess[obj->o_which])
	    {
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "『%s』と呼ぶ水薬（%s）",
			p_guess[obj->o_which], p_colors[obj->o_which]);
		else
		    snprintf(prbuf, sizeof(prbuf),
			"%d個の『%s』と呼ぶ水薬（%s）", obj->o_count,
			p_guess[obj->o_which], p_colors[obj->o_which]);
	    }
	    else if (obj->o_count == 1)
		snprintf(prbuf, sizeof(prbuf), "%sの水薬",
		    p_colors[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%d個の%sの水薬",
		    obj->o_count, p_colors[obj->o_which]);
	when FOOD:
	    if (obj->o_which == 1)
	    {
		if (obj->o_count == 1)
		    prbuf_append(fruit);
		else
		{
		    prbuf_appendf("%d個の", obj->o_count);
		    prbuf_append(fruit);
		}
	    }
	    else
		if (obj->o_count == 1)
		    snprintf(prbuf, sizeof(prbuf), "%s", "1袋の食糧");
		else
		    snprintf(prbuf, sizeof(prbuf), "%d袋の食糧", obj->o_count);
	when WEAPON:
	    if (obj->o_count > 1)
		snprintf(prbuf, sizeof(prbuf), "%d個の", obj->o_count);
	    else
		snprintf(prbuf, sizeof(prbuf), "%s", "");
	    pb = &prbuf[strlen(prbuf)];
	    if (obj->o_flags & ISKNOW)
		snprintf(pb, PRBUF_REMAIN(pb), "（%s）%s",
		    num(obj->o_hplus, obj->o_dplus), w_names[obj->o_which]);
	    else
		snprintf(pb, PRBUF_REMAIN(pb), "%s", w_names[obj->o_which]);
	when ARMOR:
	    if (obj->o_flags & ISKNOW)
		snprintf(prbuf, sizeof(prbuf), "（%s）%s",
		    num(a_class[obj->o_which] - obj->o_ac, 0),
		    a_names[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%s", a_names[obj->o_which]);
	when AMULET:
	    snprintf(prbuf, sizeof(prbuf), "%s", "イェンダーの魔除け");
	when STICK:
	    if (ws_know[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "%s%s%s（%s）",
		    ws_magic[obj->o_which].mi_name, ws_type[obj->o_which],
		    charge_str(obj), ws_made[obj->o_which]);
	    else if (ws_guess[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "『%s』と呼ぶ%s（%s）",
		    ws_guess[obj->o_which], ws_type[obj->o_which],
		    ws_made[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%sの%s",
		    ws_made[obj->o_which], ws_type[obj->o_which]);
	when RING:
	    if (r_know[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "%s指輪%s（%s）",
		    r_magic[obj->o_which].mi_name, ring_num(obj),
		    r_stones[obj->o_which]);
	    else if (r_guess[obj->o_which])
		snprintf(prbuf, sizeof(prbuf), "『%s』と呼ぶ指輪（%s）",
		    r_guess[obj->o_which], r_stones[obj->o_which]);
	    else
		snprintf(prbuf, sizeof(prbuf), "%sの指輪", r_stones[obj->o_which]);
	otherwise:
	    debug(JSTR("変なものを拾った。", "Picked up something funny"));
	    snprintf(prbuf, sizeof(prbuf), "奇妙なもの %s", unctrl(obj->o_type));
    }
    if (obj == cur_armor)
	prbuf_append("（着ている）");
    if (obj == cur_weapon)
	prbuf_append("（使っている）");
    if (obj == cur_ring[LEFT])
	prbuf_append("（左手）");
    else if (obj == cur_ring[RIGHT])
	prbuf_append("（右手）");
    return prbuf;
}


char *
inv_name(struct object *obj, bool drop)
{
    return jrogue_lang_is_japanese ? inv_name_ja(obj, drop) : inv_name_en(obj, drop);
}

/*
 * money:
 *	Add to characters purse
 */
void money(void)
{
    register struct room *rp;

    for (rp = rooms; rp < &rooms[MAXROOMS]; rp++)
	if (ce(hero, rp->r_gold))
	{
	    if (notify)
	    {
		if (!terse)
		    addmsg(JSTR("あなたは", "You found "));
		msg(JSTR("%d個の金塊を見つけた。", "%d gold pieces."),
		    rp->r_goldval);
	    }
	    purse += rp->r_goldval;
	    rp->r_goldval = 0;
	    cmov(rp->r_gold);
	    addch(FLOOR);
	    return;
	}
    msg(JSTR("その金塊はニセモノに違いない。", "That gold must have been counterfeit"));
}

/*
 * drop:
 *	put something down
 */
void drop(void)
{
    register char ch;
    register struct linked_list *obj, *nobj;
    register struct object *op;

    ch = rogue_chtype_to_char(mvwinch(stdscr, hero.y, hero.x));
    if (ch != FLOOR && ch != PASSAGE)
    {
	msg(JSTR("そこにはすでに何かが置かれている。", "There is something there already"));
	return;
    }
    if ((obj = get_item("drop", 0)) == NULL)
	return;
    op = (struct object *) ldata(obj);
    if (!dropcheck(op))
	return;
    /*
     * Take it out of the pack
     */
    if (op->o_count >= 2 && op->o_type != WEAPON)
    {
	nobj = new_item(sizeof *op);
	op->o_count--;
	op = (struct object *) ldata(nobj);
	*op = *((struct object *) ldata(obj));
	op->o_count = 1;
	obj = nobj;
	if (op->o_group != 0)
		inpack++;
    }
    else
	detach(pack, obj);
    inpack--;
    /*
     * Link it into the level object list
     */
    attach(lvl_obj, obj);
    mvaddch(hero.y, hero.x, op->o_type);
    op->o_pos = hero;
    msg(JSTR("%sを落とした。", "Dropped %s"), inv_name(op, TRUE));
}

/*
 * do special checks for dropping or unweilding|unwearing|unringing
 */
int dropcheck(struct object *op)
{
    str_t save_max;

    if (op == NULL)
	return TRUE;
    if (op != cur_armor && op != cur_weapon
	&& op != cur_ring[LEFT] && op != cur_ring[RIGHT])
	    return TRUE;
    if (op->o_flags & ISCURSED)
    {
	msg(JSTR("それはできない。その持ちものは呪われているようだ。", "You can't.  It appears to be cursed."));
	return FALSE;
    }
    if (op == cur_weapon)
	cur_weapon = NULL;
    else if (op == cur_armor)
    {
	waste_time();
	cur_armor = NULL;
    }
    else if (op == cur_ring[LEFT] || op == cur_ring[RIGHT])
    {
	switch (op->o_which)
	{
	    case R_ADDSTR:
		save_max = max_stats.s_str;
		chg_str(-op->o_ac);
		max_stats.s_str = save_max;
		break;
	    case R_SEEINVIS:
		player.t_flags &= ~CANSEE;
		extinguish(unsee);
		light(&hero);
		mvwaddch(cw, hero.y, hero.x, PLAYER);
		break;
	}
	cur_ring[op == cur_ring[LEFT] ? LEFT : RIGHT] = NULL;
    }
    return TRUE;
}

/*
 * return a new thing
 */
struct linked_list * new_thing(void)
{
    register struct linked_list *item;
    register struct object *cur;
    register int j, k;

    item = new_item(sizeof *cur);
    cur = (struct object *) ldata(item);
    cur->o_hplus = cur->o_dplus = 0;
    cur->o_damage = cur->o_hurldmg = "0d0";
    cur->o_ac = 11;
    cur->o_count = 1;
    cur->o_group = 0;
    cur->o_flags = 0;
    /*
     * Decide what kind of object it will be
     * If we haven't had food for a while, let it be food.
     */
    switch (no_food > 3 ? 2 : pick_one(things, NUMTHINGS))
    {
	when 0:
	    cur->o_type = POTION;
	    cur->o_which = pick_one(p_magic, MAXPOTIONS);
	when 1:
	    cur->o_type = SCROLL;
	    cur->o_which = pick_one(s_magic, MAXSCROLLS);
	when 2:
	    no_food = 0;
	    cur->o_type = FOOD;
	    if (rnd(100) > 10)
		cur->o_which = 0;
	    else
		cur->o_which = 1;
	when 3:
	    cur->o_type = WEAPON;
	    cur->o_which = rnd(MAXWEAPONS);
	    init_weapon(cur, cur->o_which);
	    if ((k = rnd(100)) < 10)
	    {
		cur->o_flags |= ISCURSED;
		cur->o_hplus -= rnd(3)+1;
	    }
	    else if (k < 15)
		cur->o_hplus += rnd(3)+1;
	when 4:
	    cur->o_type = ARMOR;
	    for (j = 0, k = rnd(100); j < MAXARMORS; j++)
		if (k < a_chances[j])
		    break;
	    if (j == MAXARMORS)
	    {
		debug(JSTR("不正なよろい %d を選んだ。", "Picked a bad armor %d"), k);
		j = 0;
	    }
	    cur->o_which = j;
	    cur->o_ac = a_class[j];
	    if ((k = rnd(100)) < 20)
	    {
		cur->o_flags |= ISCURSED;
		cur->o_ac += rnd(3)+1;
	    }
	    else if (k < 28)
		cur->o_ac -= rnd(3)+1;
	when 5:
	    cur->o_type = RING;
	    cur->o_which = pick_one(r_magic, MAXRINGS);
	    switch (cur->o_which)
	    {
		when R_ADDSTR:
		case R_PROTECT:
		case R_ADDHIT:
		case R_ADDDAM:
		    if ((cur->o_ac = rnd(3)) == 0)
		    {
			cur->o_ac = -1;
			cur->o_flags |= ISCURSED;
		    }
		when R_AGGR:
		case R_TELEPORT:
		    cur->o_flags |= ISCURSED;
	    }
	when 6:
	    cur->o_type = STICK;
	    cur->o_which = pick_one(ws_magic, MAXSTICKS);
	    fix_stick(cur);
	otherwise:
	    debug(JSTR("不正な種類の物を選んだ。", "Picked a bad kind of object"));
	    wait_for(' ');
    }
    return item;
}

/*
 * pick an item out of a list of nitems possible magic items
 */
int pick_one(struct magic_item *magic, int nitems)
{
    register struct magic_item *end;
    register int i;
    register struct magic_item *start;

    start = magic;
    for (end = &magic[nitems], i = rnd(100); magic < end; magic++)
	if (i < magic->mi_prob)
	    break;
    if (magic == end)
    {
	if (wizard)
	{
	    msg(JSTR("pick_oneのエラー：%d / %d個", "bad pick_one: %d from %d items"), i, nitems);
	    for (magic = start; magic < end; magic++)
		msg("%s: %d%%", magic->mi_name, magic->mi_prob);
	}
	magic = start;
    }
    return magic - start;
}
