"""Genere le C d'un faux "jeu" en plusieurs versions pour tester fix_offsets.py.

v1 -> v3 : champs decales (+0x18), entree de vtable inseree, fonctions inserees au milieu,
registres changes dans applyTurnDelta (nouveau 1er parametre), code ajoute autour des sites.
"""
import random
import sys


def source(v: int) -> str:
    random.seed(1234)
    out = ['#include <stdio.h>', '#include <string.h>', '#include <stdlib.h>',
           '#define NI __attribute__((noinline))']
    # structures : v2 insere des champs -> offsets decales
    extra = "char pad_new[0x18];" if v >= 2 else ""
    out.append(f'''
    typedef struct Item Item;
    typedef struct ItemVt {{ int (*f0)(Item*); int (*f1)(Item*); {"int (*fnew)(Item*);" if v>=2 else ""}
      int (*pad[0x20])(Item*); int (*getMaxDamage)(Item*); int (*after)(Item*); }} ItemVt;
    struct Item {{ ItemVt *vt; char name[0x40]; int maxdmg; }};
    typedef struct Stack {{ void *vt; Item *item; {extra} unsigned char count; char pad2[0x30]; short damage; }} Stack;
    typedef struct Actor {{ void *vt; char pad[0x240]; {extra} float aabb[6]; float rot[2]; char more[0x300]; Stack held; int health; }} Actor;
    volatile void *g_gamecore;
    volatile int g_sink;
    ''')
    def filler(i, ver):
        r = random.Random(i * 7 + (ver if i % 37 == 0 else 0))
        ops = []
        for k in range(r.randint(4, 14)):
            a = r.randint(1, 900)
            ops.append(r.choice([f"x = x * {a} + y;", f"y ^= x >> {a%31+1};", f"if (x > {a}) y += {a*3}; else x -= y;",
                                 f"x += buf[{a%16}];", f"buf[{a%16}] = (char)(x + {a});", f"y = y * 3 - {a};"]))
        return f"NI int filler{i}(int x, int y, char *buf) {{ {' '.join(ops)} g_sink = y; return x ^ y; }}"
    nf = 400
    order = list(range(nf))
    if v >= 2:
        order = order[:150] + [1000 + k for k in range(30)] + order[150:]
    for i in order:
        out.append(filler(i, v))
        if i == 120:
            out.append(f'''
    NI int Item_damage(Item *it) {{ return it->vt->getMaxDamage(it); }}
    NI short getDamageValue(Stack *s) {{
      if (!s->item) return 0;
      int m = Item_damage(s->item);
      {"if (s->count == 0) return -1;" if v==2 else ""}
      {"if (s->damage < -5) g_sink = 77;" if v==3 else ""}
      short d = s->damage;
      if (d > m) d = (short)m;
      if (s->count > 64) g_sink = s->count;
      printf("damage %d/%d for %s\\n", d, m, s->item->name);
      return d;
    }}''')
        if i == 200:
            out.append(f'''
    NI void applyTurnDelta({"int mode, " if v==3 else ""}Actor *a, float dx, float dy) {{
      a->rot[0] += dx * 0.15f; a->rot[1] += dy * 0.15f;
      if (a->rot[1] > 90.f) a->rot[1] = 90.f;
      if (a->rot[1] < -90.f) a->rot[1] = -90.f;
      {"a->rot[0] = a->rot[0] > 360.f ? a->rot[0] - 360.f : a->rot[0];" if v==2 else ""}
      a->aabb[0] = a->aabb[3] - dx; a->aabb[1] += dy;
      if (a->health <= 0) puts("turn: actor is dead");
      g_sink = (int)(a->aabb[0] * 100.f) + a->held.count;
    }}
    NI int resolveActor(int id, Actor **tbl, int n) {{
      for (int i = 0; i < n; i++) if (tbl[i] && tbl[i]->health == id) return i;
      {"g_sink = n;" if v==2 else ""}
      return -1;
    }}''')
        if i == 300:
            out.append(f'''
    NI void setupAndRender(Actor *a, char *ctx) {{
      for (int k = 0; k < 8; k++) ctx[k] = (char)(a->aabb[k % 6] * 2.f);
      printf("render %p\\n", (void*)ctx);
    }}
    NI void renderFrame(Actor *a, char *ctx, int third) {{
      g_sink = third * 3;
      if (third == 0) {{ ctx[3] = 9; ctx[5] = 1; g_sink += ctx[7]; }}
      {"if (third == 4) ctx[1] = (char)g_sink;" if v==3 else ""}
      {"g_sink ^= 0x55;" if v==2 else ""}
      setupAndRender(a, ctx);
      g_sink += a->held.count;
      {"g_sink -= a->health;" if v==3 else ""}
      if (g_gamecore) ctx[0] = 1;
      puts("frame done");
    }}
    NI void *getGameCore(void) {{ return (void*)g_gamecore; }}''')
    calls = " ".join(f"s += filler{i}(argc+{i}, s, buf);" for i in order)
    out.append(f'''
    int main(int argc, char **argv) {{
      char buf[64] = {{0}}; int s = 0; {calls}
      Actor *a = calloc(1, sizeof(Actor)); Stack st = {{0}};
      applyTurnDelta({"argc, " if v==3 else ""}a, 1.f, 2.f); getDamageValue(&st); renderFrame(a, buf, argc);
      g_gamecore = getGameCore(); return s + resolveActor(1, &a, 1);
    }}''')
    return "\n".join(out)


if __name__ == "__main__":
    print(source(int(sys.argv[1])))
