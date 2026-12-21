"""Complete schedule reports. Duels and free-for-all never share a fit."""
import math
from collections import defaultdict


def fit(seats,pairs):
    # L2-regularized Bradley-Terry, coordinate Newton updates.
    theta={name:0.0 for name in seats}
    counts=defaultdict(lambda:[0.,0])
    for a,b,score in pairs:
        for i,j,x in ((a,b,score),(b,a,1-score)):
            counts[i,j][0]+=x
            counts[i,j][1]+=1
    for _ in range(300):
        shift=0.
        for i in seats:
            grad=-theta[i]
            curvature=1.
            for j in seats:
                if i==j: continue
                wins,games=counts[i,j]
                expected=1/(1+math.exp(theta[j]-theta[i]))
                grad+=wins-games*expected
                curvature+=games*expected*(1-expected)
            change=max(-1.,min(1.,grad/curvature))
            theta[i]+=change
            shift=max(shift,abs(change))
        mean=sum(theta.values())/len(seats)
        for i in seats:
            theta[i]-=mean
        if shift<1e-9: break
    return {i:1000+100*v/math.log(2) for i,v in theta.items()}


def summarize(seats, games, compute_bt=True):
    """Win, draw and loss counts in seat order. FFA draws can have multiple leaders."""
    duel = {s: [0, 0, 0] for s in seats}
    ffa = {s: [0, 0, 0] for s in seats}
    by_map = {s: defaultdict(lambda: [0, 0, 0]) for s in seats}
    forfeits = dict.fromkeys(seats, 0)
    pairs = []
    for g in games:
        players, winner = g["players"], g["winner"]
        if len(players) == 2:
            pairs.append((*players, {0: 1, 1: 0, -1: .5}[winner]))
        for i, name in enumerate(players):
            draw = winner < 0 and (not g["leaders"] or i in g["leaders"])
            outcome = 0 if winner == i else 1 if draw else 2
            if len(players) == 2:
                duel[name][outcome] += 1
                by_map[name][g["terrain"]][outcome] += 1
            else:
                ffa[name][outcome] += 1
            if g["performance"][i]["forfeit"]:
                forfeits[name] += 1
    result = dict(duel=duel, ffa=ffa, by_map=by_map, forfeits=forfeits)
    if compute_bt:
        result["bt"] = fit(seats, pairs)
    return result


def anchor(scores, extra):
    """Keep all official BT differences fixed. Locate strong by its observed duel wins."""
    observations = []
    for game in extra:
        players = game["players"]
        if len(players) != 2:
            continue
        i = players.index("strong")
        z = .5 if game["winner"] < 0 else int(game["winner"] == i)
        observations.append((scores[players[1 - i]], z))
    if not observations:
        raise ValueError("缺少强档单挑记录")
    low, high = -3000., 5000.
    for _ in range(90):
        mid = (low + high) / 2
        residual = sum(z - 1 / (1 + 2 ** ((score - mid) / 100)) for score, z in observations)
        if residual > 0:
            low = mid
        else:
            high = mid
    return mid


def combined(board, zero):
    def scale(series):
        low, high = min(series.values()), max(series.values())
        return {s: 100 * (v - low) / (high - low) if high != low else 0.
                for s, v in series.items()}

    duel = scale(board["bt"])
    ffa = scale({s: w / (w + d + l) for s, (w, d, l) in board["ffa"].items()})
    table = [dict(seat=s, bt=bt, points=bt - zero, duel=board["duel"][s],
                  ffa=board["ffa"][s], duel_pct=duel[s], ffa_pct=ffa[s],
                  score=(duel[s] + ffa[s]) / 2) for s, bt in board["bt"].items()]
    return sorted(table, key=lambda r: -r["score"])
