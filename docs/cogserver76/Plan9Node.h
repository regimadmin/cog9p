/*
 * opencog/cogserver/9p/Plan9Node.h
 *
 * Standalone Plan9Node Atom that decouples OpenCog's 9P AtomSpace
 * filesystem (AtomFsIndex / NineSession) from the monolithic CogServer
 * singleton (see opencog/cogserver#76).
 *
 * Configuration and runtime telemetry are stored exclusively as typed
 * Values attached to the Plan9Node under canonical PredicateNode keys
 * (no legacy TruthValue or truth_key() references):
 *
 *   (PredicateNode "*-nine-port-*")     -- FloatValue(port), default 5640
 *   (PredicateNode "*-nine-bind-*")     -- StringValue(addr), default "127.0.0.1"
 *   (PredicateNode "*-nine-root-*")     -- StringValue(root), default "/"
 *   (PredicateNode "*-nine-readonly-*") -- BoolValue(flag), default false
 *   (PredicateNode "*-nine-running-*")  -- BoolValue(state), managed
 *   (PredicateNode "*-nine-clients-*")  -- FloatValue(count), managed
 *
 * Lifecycle is driven declaratively through Atomese execution:
 *
 *   (Trigger (Plan9Node "default"))
 *
 * which builds an AtomFsIndex over the target AtomSpace (exposing
 * /by-type/, /by-handle/, /new, and per-atom name, type, to_string,
 * outgoing/, incoming/, values/<key> with no legacy tv file), starts
 * the 9P listener, updates *-nine-running-*, and returns
 * UnisetValue(StringValue("9p://<bind>:<port><root>")).
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef _OPENCOG_PLAN9_NODE_H
#define _OPENCOG_PLAN9_NODE_H

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>

#include <opencog/atoms/base/Node.h>
#include <opencog/atoms/value/BoolValue.h>
#include <opencog/atoms/value/FloatValue.h>
#include <opencog/atoms/value/StringValue.h>
#include <opencog/atoms/value/UnisetValue.h>
#include <opencog/atomspace/AtomSpace.h>
#include <opencog/cogserver/9p/AtomFs.h>

namespace opencog
{
namespace plan9
{
/** \addtogroup grp_server
 *  @{
 */

class NinePListener;

/**
 * Standalone 9P/Styx AtomSpace server endpoint represented as a Node.
 *
 * Multiple Plan9Node instances may coexist in the same AtomSpace on
 * distinct bind addresses or ports without instantiating CogServer.
 */
class Plan9Node : public Node
{
public:
	static constexpr const char* KEY_PORT     = "*-nine-port-*";
	static constexpr const char* KEY_BIND     = "*-nine-bind-*";
	static constexpr const char* KEY_ROOT     = "*-nine-root-*";
	static constexpr const char* KEY_READONLY = "*-nine-readonly-*";
	static constexpr const char* KEY_RUNNING  = "*-nine-running-*";
	static constexpr const char* KEY_CLIENTS  = "*-nine-clients-*";

	explicit Plan9Node(const std::string& name);
	~Plan9Node() override;

	/// Execute `(Trigger (Plan9Node "name"))`: bind the 9P listener over
	/// an AtomFsIndex for `as`, set `*-nine-running-*` to BoolValue(true),
	/// and return UnisetValue(StringValue("9p://<bind>:<port><root>")).
	ValuePtr execute(AtomSpace* as) override;

	/// Stop the 9P listener, tear down its AtomFsIndex, and set
	/// `*-nine-running-*` to BoolValue(false). Returns UnisetValue(BoolValue(true)).
	ValuePtr stop(AtomSpace* as);

	bool is_running() const;
	AtomFsIndexPtr fs_index() const;

	int configured_port(AtomSpace* as) const;
	std::string configured_bind(AtomSpace* as) const;
	std::string configured_root(AtomSpace* as) const;
	bool configured_readonly(AtomSpace* as) const;

	private:
		enum class State
		{
			Stopped,
			Starting,
			Running,
			Stopping
		};

		static Handle key_handle(AtomSpace* as, const char* key_name);
		void update_runtime_values(AtomSpace* as, bool running, size_t clients);

		mutable std::mutex _mtx;
		std::condition_variable _cv;
		State _state{State::Stopped};
		AtomFsIndexPtr _index;
		std::unique_ptr<NinePListener> _listener;
		std::atomic<bool> _running{false};
	};

/** @}*/
} // namespace plan9
} // namespace opencog

#endif // _OPENCOG_PLAN9_NODE_H
