// CI only (plugin fix round P2a-fix): a spy in the instance's sclang that says in sclang.log which OSC messages of the nb voice nb_plyprc arrive at THIS sclang (its own port). The voice's own class (nb_plyprc.sc)
// listens for the same paths; this one only prints. "SVP-SC spy ready" proves that the spy itself runs, so that "nothing arrived" means something.
ProbeSpy {
	*initClass {
		StartUp.add {
			["/nb_plyprc/init", "/nb_plyprc/trig"].do { |p|
				OSCFunc({ |msg| ("SVP-SC got " ++ msg.asCompileString).postln }, p.asSymbol);
			};
			"SVP-SC spy ready".postln;
		}
	}
}
