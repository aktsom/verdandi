// an audio "engine."
// maintains some DSP processing and provides control over parameters and analysis results
// new engines should inherit from this
CroneEngine {
	// an AudioContext
	var <context;

	// list of registered commands
	var <commands;
	var <commandNames;

	// list of registered polls
	var <pollNames;

	*new { arg context, doneCallback;
		^super.new.init(context, doneCallback);
	}

	init { arg argContext, doneCallback;
		commands = List.new;
		commandNames = Dictionary.new;
		pollNames = Set.new;
		context = argContext;
		context.postln;
		fork {
			this.alloc;
			this.prRemapReplyAddrs;
			doneCallback.value(this);
		};
	}

	// the Verdandi plug-in only (the companion sets VERDANDI_PORT_REMOTE to the port of THIS instance's matron; a standalone and every other norns leave it unset and nothing here runs).
	// An engine of a script that talks to matron with a hard-coded NetAddr("127.0.0.1", 10111) (twins: /twins/waveform, /twins/duration, /twins/state ...) would reach a running standalone or another
	// plug-in instance instead of its own matron. Every NetAddr held in an instance variable of the engine that points to 127.0.0.1:10111 is pointed at this instance's port. What is sent to it is unchanged.
	prRemapReplyAddrs {
		var port = "VERDANDI_PORT_REMOTE".getenv, to, chain = List.new, c = this.class, i = 0, n = 0;
		if(port.isNil or: { port.asInteger == 10111 or: { port.asInteger <= 0 } }, { ^this });
		to = NetAddr("127.0.0.1", port.asInteger);
		while({ c.notNil }, { chain.addFirst(c); c = c.superclass });
		chain.do({ |k|
			(k.instVarNames ? #[]).do({ |name|
				var v = this.instVarAt(i);
				if(v.isKindOf(NetAddr) and: { v.port == 10111 } and: { v.ip == "127.0.0.1" }, {
					this.instVarPut(i, to);
					n = n + 1;
					("osc: % of % sent to 127.0.0.1:10111, now to this instance's matron (port %)").format(name, this.class.name, port).postln;
				});
				i = i + 1;
			});
		});
	}

	alloc {
		// subclass responsibility to allocate server resources, this method is called in a Routine so it's okay to s.sync
	}

	addPoll { arg name, func, periodic=true;
		name = name.asSymbol;
		CronePollRegistry.register(name, func, periodic:periodic);
		pollNames.add(name);
		^CronePollRegistry.getPollFromName(name);
	}

	// deinit is called in a routine
	deinit { arg doneCallback;
		postln("CroneEngine.free");
		commands.do({ arg com;
			com.oscdef.free;
		});
		pollNames.do({ arg name;
			CronePollRegistry.remove(name);
		});
		// subclass responsibility to implement free
		this.free;
		Crone.server.sync;
		doneCallback.value(this);
	}


	addCommand { arg name, format, func;
		var idx, cmd;
		name = name.asSymbol;
		postln([ "CroneEngine adding command", name, format, func ]);
		if(commandNames[name].isNil, {
			idx = commandNames.size;
			commandNames[name] = idx;
			cmd = Event.new;
			cmd.name = name;
			cmd.format = format;
			cmd.oscdef = OSCdef(name.asSymbol, {
				arg msg, time, addr, rxport;
				// ["CroneEngine rx command", msg, time, addr, rxport].postln;
				func.value(msg);
			}, ("/command/"++name).asSymbol);
			commands.add(cmd);
		}, {
			idx = commandNames[name];
		});
		^idx
	}

}


// dummy engine
Engine_None : CroneEngine {
	*new { arg context, doneCallback;
		^super.new(context, doneCallback);
	}

	alloc {}

	free {}
}
