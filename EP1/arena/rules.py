"""All rule numbers in one place (plan v0.2). Integers only; fractions floor (D40)."""
MAX_ROUNDS = 600
START_CRYSTAL = 200         # D83 (was 150)
BASE_INCOME = 5             # D79 (was 3)
COLLECTOR_INCOME = 2        # D79 (was 1); the ore loses the same amount
HOLY_INCOME = 2             # D79, per owned site per round, paid until the site is drained to neutral (D82)
HOLY_RADIUS = 2             # D81: units within this distance contest a holy site
HOLY_CAPTURE = 10           # D81: rounds of uncontested presence to capture (and to neutralise)
WRATH_ROUND = 330           # D82: from this round, each holy site you hold more than the enemy ...
HOLY_DIFF_DMG = 5           # ... hurts the enemy base this much per round (holy wrath)
ORE_AMOUNT = 500            # D85 (D84: 420, D82: 600, was 400); D84 removed the late-game extra depletion
UPGRADE_COST = 320          # D83 (D82: 250, was 300)
UPGRADE_ROUNDS = 36         # D83 (D82: 30, was 40)
POP_BASE = 10
POP_PER_BARRACKS = 10
POP_MAX = 60                # D82 (was 80)
BUILD_RADIUS = 4            # D82 (D79: 5)
ENEMY_BUILDING_EXCLUSION = 7  # D82 (was 6)
TIEBREAK_DRAW_PCT = 5
TIEBREAK_BASE_HP = 120      # D82: at round 600 a base-hp lead must be at least this to win outright
QUEUE_MAX = 5

# kind: cost, hp, atk, range, move, train_rounds, vision, tier2
UNITS = {
    'spear':    dict(cost=25,  hp=105, atk=14, range=1, move=1, train=5,  vision=4, tier2=False),
    'shield':   dict(cost=30,  hp=150, atk=10, range=1, move=1, train=6,  vision=4, tier2=False),
    'archer':   dict(cost=35,  hp=60,  atk=12, range=3, move=1, train=6,  vision=5, tier2=False),
    'knight':   dict(cost=80,  hp=350, atk=34, range=1, move=2, train=7,  vision=6, tier2=True),
    'ballista': dict(cost=130, hp=90,  atk=28, range=6, move=1, train=10, vision=4, tier2=True),
    'scout':    dict(cost=35, hp=65, atk=6, range=1, move=2, train=5, vision=8, tier2=False),
    'medic':    dict(cost=55, hp=60, atk=0, range=0, move=1, train=8, vision=4, tier2=False,
                     heal=12, heal_radius=2),
    'sapper':   dict(cost=65, hp=135, atk=8, range=1, move=1, train=8, vision=4, tier2=False,
                     building_damage=48),
}
BUILDINGS = {
    'base':      dict(cost=0,   hp=1200, build=0,  vision=6, atk=0, range=0),   # D83: no base gun
    'barracks':  dict(cost=60,  hp=450,  build=12, vision=4),
    'collector': dict(cost=65,  hp=240,  build=12, vision=4),
    'tower':     dict(cost=110, hp=450,  build=12, vision=7, atk=20, range=5),
    'beacon':    dict(cost=55, hp=160, build=10, vision=9),
    'castle':    dict(cost=240, hp=1000, build=24, vision=8, atk=28, range=5,
                      targets=2, tier2=True, train_speed=2),
    'workshop':  dict(cost=115, hp=320, build=16, vision=4, radius=3, train_bonus=2, min_train=4),
}
for kind in ('base', 'castle', 'barracks', 'workshop'):
    BUILDINGS[kind]['footprint_radius'] = 1


def footprint(kind, center):
    from .hexgrid import neighbors
    return [center, *neighbors(center)] if BUILDINGS.get(kind, {}).get('footprint_radius') else [center]


BALLISTA_COOLDOWN = 1      # can fire every round (D77; was every 2 rounds, D44)
BALLISTA_SETUP = 1         # D43 (D82 had 0): after moving, it must stay 1 round before firing
BALLISTA_BUILDING_PCT = 300  # D84 (D82: 200, was 150): ballista damage to buildings, % of its attack
BALLISTA_SPLASH_PCT = 40     # D82: enemy units next to the hit cell take this % of the ballista's attack
ARCHER_BUILDING_PCT = 50     # D82: archer damage to buildings, % of its attack

COUNTERS = {('spear', 'knight'), ('knight', 'archer'), ('archer', 'spear'),
            ('spear', 'scout'), ('archer', 'sapper'), ('knight', 'medic'),
            ('shield', 'archer'), ('knight', 'shield'), ('knight', 'ballista')}
TRAINERS = ('barracks', 'castle')
DEFENSES = ('tower', 'castle', 'base')
RANGED = {'archer', *DEFENSES}   # ballista is a projectile, not ranged (D61)


def damage(att, dfn):
    """att: unit kind, 'tower' or 'base'; dfn: unit kind or building kind."""
    a = BUILDINGS[att]['atk'] if att in DEFENSES else UNITS[att]['atk']
    if dfn in BUILDINGS:
        if att in DEFENSES:
            return 0
        if att == 'ballista':
            return a * BALLISTA_BUILDING_PCT // 100
        if att == 'sapper':
            return UNITS[att]['building_damage']
        if att == 'archer':
            return a * ARCHER_BUILDING_PCT // 100
        return a
    if (att, dfn) in COUNTERS:
        a = a * 3 // 2
    if dfn == 'shield' and att in RANGED:
        a = a // 2
    return a


def splash(dfn):
    """ballista ring splash taken by a unit of kind dfn (D82, D83)"""
    return UNITS['ballista']['atk'] * BALLISTA_SPLASH_PCT // 100


def damage_table():
    atts = list(UNITS) + list(DEFENSES)
    dfns = list(UNITS) + ['building']
    return {a: {d: damage(a, 'base' if d == 'building' else d) for d in dfns} for a in atts}


def public_rules():
    return dict(ROSTER_VERSION=3, TRAINERS=TRAINERS, MAX_ROUNDS=MAX_ROUNDS, START_CRYSTAL=START_CRYSTAL, BASE_INCOME=BASE_INCOME,
                COLLECTOR_INCOME=COLLECTOR_INCOME, HOLY_INCOME=HOLY_INCOME,
                HOLY_RADIUS=HOLY_RADIUS, HOLY_CAPTURE=HOLY_CAPTURE, ORE_AMOUNT=ORE_AMOUNT,
                UPGRADE_COST=UPGRADE_COST, UPGRADE_ROUNDS=UPGRADE_ROUNDS, POP_BASE=POP_BASE,
                POP_PER_BARRACKS=POP_PER_BARRACKS, POP_MAX=POP_MAX, BUILD_RADIUS=BUILD_RADIUS,
                ENEMY_BUILDING_EXCLUSION=ENEMY_BUILDING_EXCLUSION, QUEUE_MAX=QUEUE_MAX,
                BALLISTA_COOLDOWN=BALLISTA_COOLDOWN, BALLISTA_SETUP=BALLISTA_SETUP,
                BALLISTA_BUILDING_PCT=BALLISTA_BUILDING_PCT, BALLISTA_SPLASH_PCT=BALLISTA_SPLASH_PCT,
                ARCHER_BUILDING_PCT=ARCHER_BUILDING_PCT, WRATH_ROUND=WRATH_ROUND,
                HOLY_DIFF_DMG=HOLY_DIFF_DMG, TIEBREAK_BASE_HP=TIEBREAK_BASE_HP,
                UNITS=UNITS, BUILDINGS=BUILDINGS, DAMAGE=damage_table())
