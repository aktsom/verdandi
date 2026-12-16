// Verdandi plug-in companion only (plugin stage P1, fix round 2): after the class library is compiled and norns' start-up ran, ONE or two plain lines in sclang.log say whether the SuperCollider extensions
// the packs bring are classes sclang knows. The CI reads them (a fresh PC must have MiPlaits), the owner can read them too. Nothing is changed. This folder is only in the companion's runtime (sc/companion-check),
// never in the standalone's zip.
VerdandiCompanionCheck {
	*initClass {
		StartUp.add { this.run };
	}

	*run {
		var home, total = 0, missing = List.new, packs = List.new;
		home = "NORNS_HOME".getenv;
		if(home.isNil or: { home.isEmpty }) { ^this };
		try {
			[home +/+ "extensions", home +/+ ".local/share/SuperCollider/Extensions"].do { |ext|
				if(File.exists(ext)) {
					PathName(ext).folders.do { |pack|
						var units = pack.fullPath +/+ "UNITS.txt";
						packs.add(pack.folderName);
						if(File.exists(units)) {
							File.readAllString(units).split($\n).do { |name|
								name = name.stripWhiteSpace;
								if(name.size > 0) {
									total = total + 1;
									if(name.asSymbol.asClass.isNil) { missing.add(name) };
								};
							};
						};
					};
				};
			};
		} { |err|
			("### companion check could not run: " ++ err.errorString).postln;
			^this
		};
		("companion check: packs " ++ packs.asArray.sort.join(", ") ++ "; " ++ total ++ " UGens listed, " ++ missing.size ++ " without a class").postln;
		("companion check: MiPlaits class " ++ if(\MiPlaits.asClass.notNil) { "found" } { "NOT FOUND" }).postln;
	}
}
