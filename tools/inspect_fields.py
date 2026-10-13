with open("data/realots-map/dat/moveuse.dat", "r", encoding="latin-1") as f:
    for line in f:
        if "Field Damage" in line or "2118" in line or "2123" in line or "2127" in line:
            if "Collision" in line or "Damage" in line:
                print(line.strip())
