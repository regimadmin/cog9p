/*
 * opencog/cogserver/9p/Plan9Node.cc
 *
 * Standalone Plan9Node implementation for opencog/cogserver#76.
 *
 * Connects declarative Atomese lifecycle control `(Trigger (Plan9Node ...))`
 * to AtomFsIndex (/by-type/, /by-handle/, /new, and per-atom name, type,
 * to_string, outgoing/, incoming/, values/<key>), using PredicateNode-keyed
 * Values for all configuration and runtime telemetry (#71, #73, #74, #75, #76).
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <opencog/cogserver/9p/Plan9Node.h>

#include <sstream>
#include <stdexcept>

namespace opencog
{
namespace plan9
{

/// Placeholder listener wrapping NineSession / transport over an AtomFsIndex.
class NinePListener
{
public:
	NinePListener(AtomFsIndexPtr index, std::string bind_addr, int port,
	              std::string root_path, bool readonly)
		: _index(std::move(index)),
		  _bind(std::move(bind_addr)),
		  _port(port),
		  _root(std::move(root_path)),
		  _readonly(readonly)
	{
	}

	void start()
	{
		// Bind 9P2000 / Styx transport and serve _index->root() per client session.
	}

	void stop()
	{
		// Close listener socket and drain active NineSession instances before
		// releasing _index (AtomFsIndex must outlive every NineSession).
	}

	size_t client_count() const { return 0; }

private:
	AtomFsIndexPtr _index;
	std::string _bind;
	int _port;
	std::string _root;
	bool _readonly;
};

Plan9Node::Plan9Node(const std::string& name)
	: Node(PLAN9_NODE, name)
{
}

Plan9Node::~Plan9Node()
{
	std::unique_ptr<NinePListener> listener_to_stop;
	AtomFsIndexPtr index_to_release;
	{
		std::unique_lock<std::mutex> lk(_mtx);
		_cv.wait(lk, [this] {
			return _state != State::Starting && _state != State::Stopping;
		});
		listener_to_stop = std::move(_listener);
		index_to_release = std::move(_index);
		_running.store(false);
		_state = State::Stopped;
	}
	// Drain and destroy the listener outside _mtx before releasing AtomFsIndex,
	// ensuring AtomFsIndex outlives every active NineSession without lock inversion.
	if (listener_to_stop) {
		listener_to_stop->stop();
		listener_to_stop.reset();
	}
	index_to_release.reset();
}

Handle Plan9Node::key_handle(AtomSpace* as, const char* key_name)
{
	if (!as) {
		throw std::invalid_argument("Plan9Node requires a valid AtomSpace");
	}
	return as->add_node(PREDICATE_NODE, key_name);
}

int Plan9Node::configured_port(AtomSpace* as) const
{
	Handle k = key_handle(as, KEY_PORT);
	ValuePtr v = getValue(k);
	if (v && v->get_type() == FLOAT_VALUE) {
		const auto& vec = FloatValueCast(v)->value();
		if (!vec.empty() && vec[0] >= 1.0 && vec[0] <= 65535.0) {
			return static_cast<int>(vec[0]);
		}
	}
	return 5640;
}

std::string Plan9Node::configured_bind(AtomSpace* as) const
{
	Handle k = key_handle(as, KEY_BIND);
	ValuePtr v = getValue(k);
	if (v && v->get_type() == STRING_VALUE) {
		const auto& vec = StringValueCast(v)->value();
		if (!vec.empty() && !vec[0].empty()) {
			return vec[0];
		}
	}
	return "127.0.0.1";
}

std::string Plan9Node::configured_root(AtomSpace* as) const
{
	Handle k = key_handle(as, KEY_ROOT);
	ValuePtr v = getValue(k);
	if (v && v->get_type() == STRING_VALUE) {
		const auto& vec = StringValueCast(v)->value();
		if (!vec.empty() && !vec[0].empty()) {
			return vec[0];
		}
	}
	return "/";
}

bool Plan9Node::configured_readonly(AtomSpace* as) const
{
	Handle k = key_handle(as, KEY_READONLY);
	ValuePtr v = getValue(k);
	if (v && v->get_type() == BOOL_VALUE) {
		const auto& vec = BoolValueCast(v)->value();
		if (!vec.empty()) {
			return vec[0];
		}
	}
	return false;
}

void Plan9Node::update_runtime_values(AtomSpace* as, bool running, size_t clients)
{
	if (!as) return;
	setValue(key_handle(as, KEY_RUNNING),
	         createBoolValue(running));
	setValue(key_handle(as, KEY_CLIENTS),
	         createFloatValue(static_cast<double>(clients)));
}

ValuePtr Plan9Node::execute(AtomSpace* as)
{
	// Read PredicateNode-keyed configuration outside _mtx to avoid AB-BA lock
	// ordering cycles with AtomSpace / Atom internal locks.
	const std::string bind_addr = configured_bind(as);
	const int port              = configured_port(as);
	const std::string root_path = configured_root(as);
	const bool readonly         = configured_readonly(as);

	bool need_start = false;
	{
		std::unique_lock<std::mutex> lk(_mtx);
		_cv.wait(lk, [this] {
			return _state != State::Starting && _state != State::Stopping;
		});
		if (_state == State::Stopped) {
			_state = State::Starting;
			need_start = true;
		}
	}

	if (need_start) {
		size_t clients = 0;
		try {
			// Non-owning shared_ptr alias; upstream AtomSpace::shared_from_this()
			// or AtomSpacePtr parameter replaces this when wired into ExecuteLink.
			AtomSpacePtr as_ptr(as, [](AtomSpace*) {});
			AtomFsIndexPtr new_index = std::make_shared<AtomFsIndex>(as_ptr);
			auto new_listener = std::make_unique<NinePListener>(
				new_index, bind_addr, port, root_path, readonly);
			new_listener->start();
			clients = new_listener->client_count();

			{
				std::lock_guard<std::mutex> lk(_mtx);
				_index = std::move(new_index);
				_listener = std::move(new_listener);
				_running.store(true);
				_state = State::Running;
			}
			_cv.notify_all();
		} catch (...) {
			{
				std::lock_guard<std::mutex> lk(_mtx);
				_running.store(false);
				_state = State::Stopped;
			}
			_cv.notify_all();
			throw;
		}
		// Update managed runtime Values outside _mtx.
		update_runtime_values(as, true, clients);
	}

	std::ostringstream uri;
	uri << "9p://" << bind_addr << ":" << port << root_path;
	return createUnisetValue(createStringValue(uri.str()));
}

ValuePtr Plan9Node::stop(AtomSpace* as)
{
	std::unique_ptr<NinePListener> listener_to_stop;
	AtomFsIndexPtr index_to_release;
	bool need_stop = false;
	{
		std::unique_lock<std::mutex> lk(_mtx);
		_cv.wait(lk, [this] {
			return _state != State::Starting && _state != State::Stopping;
		});
		if (_state == State::Running) {
			_state = State::Stopping;
			listener_to_stop = std::move(_listener);
			index_to_release = std::move(_index);
			_running.store(false);
			need_stop = true;
		}
	}

	if (need_stop) {
		try {
			if (listener_to_stop) {
				listener_to_stop->stop();
				listener_to_stop.reset();
			}
			index_to_release.reset();
		} catch (...) {
			{
				std::lock_guard<std::mutex> lk(_mtx);
				_state = State::Stopped;
			}
			_cv.notify_all();
			throw;
		}
		{
			std::lock_guard<std::mutex> lk(_mtx);
			_state = State::Stopped;
		}
		_cv.notify_all();
	}

	// Update managed runtime Values outside _mtx.
	update_runtime_values(as, false, 0);
	return createUnisetValue(createBoolValue(true));
}

bool Plan9Node::is_running() const
{
	return _running.load();
}

AtomFsIndexPtr Plan9Node::fs_index() const
{
	std::lock_guard<std::mutex> lk(_mtx);
	return _index;
}

} // namespace plan9
} // namespace opencog
