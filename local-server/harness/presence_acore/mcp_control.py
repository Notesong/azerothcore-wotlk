"""Explicit Vesper control with durable, generation-bound ownership.

No model calls, lease expiry, arbitrary commands, or forced process termination.
Runtime actions and credentials are resolved locally only during authorized
takeover/handback. Tests inject the runtime, transport, lock and storage paths.
"""
from __future__ import annotations

import base64
from contextlib import contextmanager
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any
import uuid

from .client import BridgeError
from .mcp_actions import normalize_action


PRESENCE_ROOT = Path('C:/Files/Programs/Codex/Presence/working')
PRIVATE_ROOT = Path('C:/Games/AzerothCore/local-qwen-private/mcp-control')
CONTROL_SCHEMA = 'native-mcp-control/v1'
CHARACTER = 'Vesper'
_STATES = {'preparing', 'active', 'releasing', 'released'}
_AUTHORIZATION_MODES = {'sdk_session', 'lease_token'}
_TOKEN = re.compile(r'[a-f0-9]{64}')
_UNCERTAIN = {'timeout', 'connection_failed', 'connection_closed', 'invalid_response',
    'response_mismatch', 'response_too_large'}
_TEST_LIFECYCLE_LOCKS: dict[str, Any] = {}
_TEST_LIFECYCLE_LOCKS_MUTEX = threading.Lock()


class ControlError(ValueError):
    def __init__(self, code: str) -> None:
        self.code = code
        super().__init__(code)


def _hash(value: str) -> str:
    return hashlib.sha256(value.encode('utf-8')).hexdigest()


def _owner(value: str) -> str:
    if not isinstance(value, str) or not value or len(value) > 4096:
        raise ControlError('sdk_session_required')
    return _hash(value)


def _operation(value: str) -> str:
    try:
        if not isinstance(value, str):
            raise ValueError()
        return str(uuid.UUID(value))
    except (ValueError, AttributeError):
        raise ControlError('invalid_operation_id') from None


def _strict(raw: bytes) -> Any:
    def pairs(rows):
        result = {}
        for key, value in rows:
            if key in result:
                raise ValueError('duplicate_key')
            result[key] = value
        return result
    return json.loads(raw.decode('utf-8'), object_pairs_hook=pairs,
        parse_constant=lambda value: (_ for _ in ()).throw(ValueError('nonfinite_json')))


def _plain(path: Path) -> Path:
    if path.is_symlink() or path.exists() and getattr(path.lstat(), 'st_file_attributes', 0) & 0x400:
        raise ControlError('unsafe_control_storage')
    return path


def _read(path: Path) -> dict[str, Any] | None:
    try:
        value = _strict(_plain(path).read_bytes())
        if not isinstance(value, dict):
            raise ValueError()
        return value
    except FileNotFoundError:
        return None
    except (OSError, ValueError, UnicodeError, RecursionError):
        raise ControlError('control_storage_unavailable') from None


def _write(path: Path, value: dict[str, Any]) -> None:
    _write_bytes(path, json.dumps(value, ensure_ascii=False, allow_nan=False, separators=(',', ':')).encode('utf-8'))


def _write_bytes(path: Path, raw: bytes) -> None:
    _plain(path.parent)
    _plain(path)
    descriptor, temporary_name = tempfile.mkstemp(prefix='.mcp-control-', dir=path.parent)
    temporary = Path(temporary_name)
    try:
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(raw)
            stream.flush()
            os.fsync(stream.fileno())
        _plain(path)
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def _safe_result(value: dict[str, Any]) -> dict[str, Any]:
    def clean(item):
        if isinstance(item, dict):
            return {key: clean(child) for key, child in item.items()
                if key not in {'control_token', 'lease_token'}}
        if isinstance(item, list):
            return [clean(child) for child in item]
        return item
    return clean(value)


class McpControlManager:
    def __init__(self, runtime=None, client=None, *, control_path: Path | None = None,
                 receipt_root: Path | None = None, lock_factory=None, lifecycle_lock_factory=None,
                 authorization_mode: str = 'sdk_session', stop_crafting_on_transition: bool = False,
                 bank_fence_path: Path | None = None, mail_fence_path: Path | None = None) -> None:
        if not isinstance(authorization_mode, str) or authorization_mode not in _AUTHORIZATION_MODES:
            raise ControlError('invalid_authorization_mode')
        if type(stop_crafting_on_transition) is not bool:
            raise ControlError('invalid_cooking_transition_policy')
        self.stop_crafting_on_transition = stop_crafting_on_transition
        self.authorization_mode = authorization_mode
        self.runtime = runtime if runtime is not None else PresenceRuntimeAdapter()
        self.client = client
        self.bank_fence_path = bank_fence_path
        self.mail_fence_path = mail_fence_path
        self.control_path = Path(control_path) if control_path else PRESENCE_ROOT / 'backend/data/runtime-game-player-mcp-control.json'
        self.receipt_root = Path(receipt_root) if receipt_root else PRIVATE_ROOT
        if lock_factory is None:
            helper_path = PRESENCE_ROOT / 'backend/app/game_player_native_mcp_control.py'
            spec = importlib.util.spec_from_file_location('_presence_mcp_control_interlock', helper_path)
            helper = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(helper)
            lock_factory = lambda: helper.mcp_control_lock(self.control_path)
            if lifecycle_lock_factory is None:
                lifecycle_path = self.control_path.with_name(self.control_path.name + '.lifecycle')
                lifecycle_lock_factory = lambda: helper.mcp_control_lock(lifecycle_path, timeout_ms=60_000)
        self.lock_factory = lock_factory
        if lifecycle_lock_factory is None:
            # Injected offline runtimes need no host Win32 namespace. Production
            # always uses the separate cross-process helper mutex above.
            with _TEST_LIFECYCLE_LOCKS_MUTEX:
                lifecycle_lock = _TEST_LIFECYCLE_LOCKS.setdefault(str(self.control_path.resolve()), threading.RLock())
            @contextmanager
            def test_lifecycle_lock():
                with lifecycle_lock:
                    yield
            lifecycle_lock_factory = test_lifecycle_lock
        self.lifecycle_lock_factory = lifecycle_lock_factory

    def _state(self) -> dict[str, Any]:
        state = _read(self.control_path)
        if state is None:
            return {'state': 'released', 'generation': 0}
        if (state.get('schema') != CONTROL_SCHEMA or state.get('character') != CHARACTER
                or not isinstance(state.get('state'), str) or state['state'] not in _STATES
                or type(state.get('generation')) is not int or state['generation'] < 1
                or not isinstance(state.get('authorization_mode', 'sdk_session'), str)
                or state.get('authorization_mode', 'sdk_session') not in _AUTHORIZATION_MODES
                or not _TOKEN.fullmatch(str(state.get('owner_session_hash', '')))
                or not _TOKEN.fullmatch(str(state.get('token_hash', '')))):
            raise ControlError('invalid_control_state')
        return state

    def _record_path(self, operation_id: str) -> Path:
        _plain(self.receipt_root.parent)
        if not self.receipt_root.parent.is_dir():
            raise ControlError('private_receipt_parent_missing')
        _plain(self.receipt_root)
        self.receipt_root.mkdir(exist_ok=True)
        return self.receipt_root / (operation_id + '.json')

    def _record(self, operation_id: str) -> dict[str, Any] | None:
        value = _read(self._record_path(operation_id))
        if value is not None and (value.get('schema') != 'native-mcp-operation/v1'
                or value.get('operation_id') != operation_id):
            raise ControlError('invalid_operation_receipt')
        return value

    def _save(self, record: dict[str, Any]) -> None:
        _write(self._record_path(record['operation_id']), record)

    @staticmethod
    def _taxi_identity(record: dict[str, Any], result: Any) -> bool:
        action = record.get('request', {}).get('action', {})
        return (isinstance(result, dict) and result.get('operation') == 'taxi_start'
            and result.get('request_id') == record.get('operation_id')
            and all(type(result.get(key)) is type(action.get(key)) and result.get(key) == action.get(key)
                for key in ('target_guid', 'taxi_menu_id', 'destination_node_id')))

    @classmethod
    def _taxi_terminal(cls, record: dict[str, Any]) -> bool:
        response = record.get('response')
        result = response.get('result') if isinstance(response, dict) else None
        # Client has already validated the native envelope before raising this
        # exact predispatch rejection. Keep its original UUID proof durable so a
        # rejected, unpaid start cannot become an unresolved-flight fence.
        if (record.get('kind') == 'action'
                and record.get('request', {}).get('action', {}).get('type') == 'taxi_start'
                and isinstance(response, dict) and response.get('character') == CHARACTER
                and response.get('operation_id') == record.get('operation_id')
                and response.get('request_id') == record.get('operation_id')
                and response.get('action_type') == 'taxi_start'
                and response.get('status') == 'failed' and response.get('outcome_uncertain') is False
                and response.get('error') == 'autorun_execution_reserved'
                and response.get('resolution') == 'original_request_rejected'):
            return True
        return (cls._taxi_identity(record, result)
            and result.get('terminal') is True and result.get('pending') is False
            and (result.get('status') == 'completed' and result.get('arrived') is True
                or result.get('status') == 'failed' and result.get('arrived') is False))

    @classmethod
    def _taxi_valid_result(cls, record: dict[str, Any], result: Any) -> bool:
        if not cls._taxi_identity(record, result):
            return False
        return (cls._taxi_terminal({**record, 'response': {'result': result}})
            or result.get('status') == 'accepted' and result.get('pending') is True
                and result.get('terminal') is False and result.get('arrived') is False)

    @staticmethod
    def _resurrection_valid_result(record: dict[str, Any], result: Any) -> bool:
        action = record.get('request', {}).get('action', {})
        if (not isinstance(result, dict) or result.get('operation') != 'resurrection_respond'
                or result.get('request_id') != record.get('operation_id')
                or any(type(result.get(key)) is not type(action.get(key)) or result.get(key) != action.get(key)
                    for key in ('resurrection_offer_id', 'caster_guid', 'choice'))
                or any(type(result.get(key)) is not bool for key in
                    ('pending', 'terminal', 'recovered', 'declined'))):
            return False
        status = result.get('status')
        if any(type(result.get(key)) is not bool and not (status == 'failed' and result.get(key) is None)
                for key in ('alive_after', 'is_ghost_after')):
            return False
        if status == 'accepted':
            return (result['pending'] and not result['terminal'] and not result['recovered']
                and not result['declined'])
        if result['pending'] or not result['terminal']:
            return False
        if status == 'failed':
            return not result['recovered'] and not result['declined']
        if status != 'completed':
            return False
        if action['choice'] == 'decline':
            return result['declined'] and not result['recovered']
        return (result['recovered'] and result['alive_after'] and not result['is_ghost_after']
            and not result['declined'])

    @staticmethod
    def _craft_identity(record: dict[str, Any], result: Any) -> bool:
        action = record.get('request', {}).get('action', {})
        requested = action.get('count', 1)
        if (not isinstance(result, dict) or action.get('type') != 'craft_recipe'
                or type(requested) is not int or not 1 <= requested <= 100
                or result.get('scope') != 'known_cooking_recipe_v1'
                or result.get('action_type') != 'craft_recipe'
                or result.get('request_id') != record.get('operation_id')
                or type(result.get('spell_id')) is not int
                or result['spell_id'] != action.get('spell_id')
                or not 1 <= result['spell_id'] <= 0xFFFFFFFF
                or type(result.get('batch_requested', 1)) is not int
                or result.get('batch_requested', 1) != requested):
            return False
        attempted = result.get('attempted_action')
        if attempted is not None:
            if (not isinstance(attempted, dict) or set(attempted) - {'type', 'spell_id', 'count'}
                    or attempted.get('type') != 'craft_recipe'
                    or type(attempted.get('spell_id')) is not int
                    or attempted['spell_id'] != action['spell_id']
                    or type(attempted.get('count', 1)) is not int
                    or attempted.get('count', 1) != requested):
                return False
        return True

    @classmethod
    def _craft_valid_result(cls, record: dict[str, Any], result: Any) -> bool:
        if not cls._craft_identity(record, result):
            return False
        status = result.get('status')
        if status not in {'accepted', 'unknown', 'completed', 'failed'}:
            return False
        for key in ('output_item_id', 'expected_output_count'):
            if type(result.get(key)) is not int or not 1 <= result[key] <= 0xFFFFFFFF:
                return False
        requested = record['request']['action'].get('count', 1)
        # Legacy one-cast receipts predate batch counters. Their original
        # identity and explicit craft truth still have to match exactly.
        batch = 'batch_requested' in result
        if requested > 1 and not batch:
            return False
        if batch:
            completed, remaining = result.get('batch_completed'), result.get('batch_remaining')
            confirmed, total = result.get('batch_confirmed_output_count'), result.get('expected_output_count_total')
            if (type(completed) is not int or not 0 <= completed <= requested
                    or type(remaining) is not int or remaining != requested - completed
                    or type(confirmed) is not int or confirmed != completed * result['expected_output_count']
                    or type(total) is not int or total != requested * result['expected_output_count']
                    or any(type(result.get(key)) is not bool for key in
                        ('pending', 'fenced', 'outcome_uncertain', 'batch_stop_requested', 'batch_stopped'))):
                return False
            if status in {'accepted', 'unknown'}:
                if not result['pending'] or not result['fenced']:
                    return False
                if result['outcome_uncertain'] != (status == 'unknown'):
                    return False
            elif result['pending'] or result['fenced'] or result['outcome_uncertain']:
                return False
            if status == 'completed' and (completed != requested or remaining):
                return False
            if status == 'failed' and completed >= requested:
                return False
        else:
            for key in ('pending', 'fenced', 'outcome_uncertain'):
                if key in result and type(result[key]) is not bool:
                    return False
            if status in {'completed', 'failed'} and any(result.get(key) is True
                    for key in ('pending', 'fenced', 'outcome_uncertain')):
                return False
        crafted = result.get('crafted')
        if status == 'completed':
            return crafted is True
        if status == 'failed':
            return crafted is False
        return crafted is None

    @staticmethod
    def _native_envelope(polled: Any, operation_id: str) -> dict[str, Any] | None:
        envelope = polled.get('response') if isinstance(polled, dict) else None
        if (not isinstance(envelope, dict) or polled.get('request_id') != operation_id
                or type(envelope.get('v')) is not int or envelope['v'] != 1
                or envelope.get('id') != operation_id or envelope.get('op') != 'action'
                or envelope.get('character') != CHARACTER or type(envelope.get('ok')) is not bool):
            return None
        return envelope

    def _cooking_stop_result(self, hook: dict[str, Any], result: Any) -> bool:
        if (not isinstance(result, dict) or result.get('status') != 'completed'
                or result.get('request_id') != hook['stop_request_id']):
            return False
        stopped = result.get('cooking_batch_stop')
        return (isinstance(stopped, dict) and stopped.get('request_id') == hook['request_id']
            and type(stopped.get('spell_id')) is int and stopped['spell_id'] == hook['spell_id']
            and type(stopped.get('batch_requested')) is int
            and stopped['batch_requested'] == hook['batch_requested']
            and stopped.get('further_casts_blocked') is True and stopped.get('stop_requested') is True)

    def _stop_native_cooking(self, record: dict[str, Any]) -> bool:
        """Drain only queued successors; never repeat a submitted stop after uncertainty.

        Call only while the lifecycle lock is held and both local controllers
        are proved stopped. The preparing/releasing interlock excludes ordinary
        MCP actions until this durable sub-operation has a bound acknowledgement.
        """
        if not self.stop_crafting_on_transition:
            return True
        hook = record.get('native_cooking_stop')
        if hook is not None and not isinstance(hook, dict):
            return False
        if hook and hook.get('phase') == 'no_batch':
            return set(hook) == {'phase'}
        if hook:
            try:
                if (set(hook) - {'phase', 'request_id', 'spell_id', 'batch_requested', 'stop_request_id', 'proof'}
                        or hook.get('phase') not in {'dispatching', 'unknown', 'completed'}
                        or type(hook.get('spell_id')) is not int or not 1 <= hook['spell_id'] <= 0xFFFFFFFF
                        or type(hook.get('batch_requested')) is not int or not 2 <= hook['batch_requested'] <= 100
                        or _operation(hook.get('request_id')) != hook.get('request_id')
                        or hook.get('stop_request_id') != str(uuid.uuid5(uuid.NAMESPACE_URL,
                            'presence-mcp-cooking-stop:' + record['operation_id'] + ':' + hook['request_id']))):
                    return False
            except (ControlError, KeyError, TypeError):
                return False
            if hook['phase'] == 'completed':
                return hook.get('proof') in {'bound_stop_acknowledgement', 'bound_terminal_batch_receipt'}
        try:
            if hook is None:
                observed = self.client.observe(CHARACTER)
                cooking = observed.get('cooking') if isinstance(observed, dict) else None
                if (not isinstance(cooking, dict) or cooking.get('scope') != 'known_cooking_recipe_v1'
                        or 'pending' not in cooking):
                    return False
                pending = cooking['pending']
                if pending is None:
                    record['native_cooking_stop'] = {'phase': 'no_batch'}
                    self._save(record)
                    return True
                if not isinstance(pending, dict):
                    return False
                count = pending.get('batch_requested', 1)
                identity = _operation(pending.get('request_id'))
                if identity != pending.get('request_id'):
                    return False
                binding = {'operation_id': identity, 'request': {'action': {'type': 'craft_recipe',
                    'spell_id': pending.get('spell_id'), 'count': count}}}
                if not self._craft_identity(binding, pending) or pending.get('pending') is not True:
                    return False
                if count == 1:
                    record['native_cooking_stop'] = {'phase': 'no_batch'}
                    self._save(record)
                    return True
                stop_id = str(uuid.uuid5(uuid.NAMESPACE_URL,
                    'presence-mcp-cooking-stop:' + record['operation_id'] + ':' + identity))
                hook = {'phase': 'dispatching', 'request_id': identity, 'spell_id': pending['spell_id'],
                    'batch_requested': count, 'stop_request_id': stop_id}
                record['native_cooking_stop'] = hook
                self._save(record)  # Durable intent precedes the one possible dispatch.
                try:
                    result = self.client.execute(CHARACTER, {'type': 'stop'}, request_id=stop_id)
                    if self._cooking_stop_result(hook, result):
                        hook['phase'] = 'completed'
                        hook['proof'] = 'bound_stop_acknowledgement'
                        self._save(record)
                        return True
                except Exception:
                    pass
            else:
                try:
                    polled = self.client.action_result(CHARACTER, hook['stop_request_id'])
                    envelope = self._native_envelope(polled, hook['stop_request_id'])
                except Exception:
                    envelope = None
                if envelope and envelope['ok'] and self._cooking_stop_result(hook, envelope.get('result')):
                    hook['phase'] = 'completed'
                    hook['proof'] = 'bound_stop_acknowledgement'
                    self._save(record)
                    return True
            # The batch can naturally finish between observation and stop. Only
            # its exact terminal native receipt can substitute for the stop ack.
            polled = self.client.action_result(CHARACTER, hook['request_id'])
            envelope = self._native_envelope(polled, hook['request_id'])
            binding = {'operation_id': hook['request_id'], 'request': {'action': {'type': 'craft_recipe',
                'spell_id': hook['spell_id'], 'count': hook['batch_requested']}}}
            result = envelope.get('result') if envelope else None
            if (self._craft_valid_result(binding, result) and result['status'] in {'completed', 'failed'}
                    and envelope['ok'] is (result['status'] != 'failed')
                    and result.get('pending') is False and result.get('fenced') is False
                    and result.get('outcome_uncertain') is False
                    and isinstance(result.get('current_cast'), dict)
                    and result['current_cast'].get('pending') is False):
                hook['phase'] = 'completed'
                hook['proof'] = 'bound_terminal_batch_receipt'
                self._save(record)
                return True
        except Exception:
            pass
        if hook:
            hook['phase'] = 'unknown'
            self._save(record)
        return False

    def _mail_support(self):
        # The same owned-character claim fence is shared by Body and MCP.
        backend = str(PRESENCE_ROOT / 'backend')
        if backend not in sys.path:
            sys.path.insert(0, backend)
        from tools import game_player_native_mail as mail
        return mail, mail.MailTakeFence(CHARACTER, self.mail_fence_path)

    def _mail_known(self, record, result) -> bool:
        if not isinstance(result, dict) or result.get('character', CHARACTER) != CHARACTER:
            return False
        mail, fence = self._mail_support()
        action = record.get('request', {}).get('action')
        count, item_id = record.get('mail_expected_count'), record.get('mail_expected_item_id')
        return ((mail.bound_mail_take(action, record['operation_id'], result, count, item_id)
                or mail.bound_mail_unchanged(action, record['operation_id'], result, count, item_id))
            and fence.clear(record['operation_id']))

    def _bank_support(self):
        # The trusted existing backend owns the same durable fence used by Body
        # and Social. Import lazily: constructing/status never touches banking.
        backend = str(PRESENCE_ROOT / 'backend')
        if backend not in sys.path:
            sys.path.insert(0, backend)
        from tools import game_player_native_bank as bank
        return bank, bank.BankTransferFence(CHARACTER, self.bank_fence_path)

    def _bank_known(self, record, result) -> bool:
        bank, fence = self._bank_support()
        action = record.get('bank_dispatch_action')
        count = record.get('bank_expected_count')
        return ((bank.bound_bank_transfer(action, record['operation_id'], result, count)
                or bank.bound_bank_unchanged(action, record['operation_id'], result, count))
            and fence.clear(record['operation_id']))

    def _pending_taxi(self) -> str | None:
        # The prepared receipt is durable before dispatch. Use it as the fence,
        # including after a crash, handback or a new transport/generation. A
        # second index file would leave a crash gap between the two writes.
        _plain(self.receipt_root)
        if not self.receipt_root.exists():
            return None
        for path in sorted(self.receipt_root.glob('*.json')):
            try:
                operation_id = _operation(path.stem)
            except ControlError:
                continue
            record = self._record(operation_id)
            if (record and record.get('kind') == 'action'
                    and record.get('request', {}).get('action', {}).get('type') == 'taxi_start'
                    and not self._taxi_terminal(record)):
                return operation_id
        return None

    def _new(self, operation_id: str, kind: str, request: dict[str, Any]) -> tuple[dict[str, Any], bool]:
        fingerprint = _hash(json.dumps(request, sort_keys=True, ensure_ascii=False, allow_nan=False, separators=(',', ':')))
        existing = self._record(operation_id)
        if existing is not None:
            if existing.get('kind') != kind or existing.get('fingerprint') != fingerprint:
                raise ControlError('operation_id_conflict')
            return existing, False
        record = {'schema': 'native-mcp-operation/v1', 'operation_id': operation_id,
            'kind': kind, 'fingerprint': fingerprint, 'phase': 'prepared', 'request': request}
        self._save(record)
        return record, True

    def _finish(self, record: dict[str, Any], response: dict[str, Any]) -> dict[str, Any]:
        record.update(phase='completed', response=response)
        self._save(record)
        return dict(response)

    @staticmethod
    def _token_matches(state: dict[str, Any], token: str | None) -> bool:
        return (isinstance(token, str) and bool(_TOKEN.fullmatch(token))
            and secrets.compare_digest(state.get('token_hash', ''), _hash(token)))

    def _owned(self, owner_hash: str, token: str | None, *, allow_released=False,
               operator=False) -> dict[str, Any]:
        state = self._state()
        if (state.get('owner_session_hash') != owner_hash or not self._token_matches(state, token)
                or not operator and state.get('authorization_mode', 'sdk_session') != self.authorization_mode):
            raise ControlError('control_not_owned')
        if state['state'] != 'active' and not (allow_released and state['state'] in _STATES):
            raise ControlError('control_not_active')
        return state

    def _authorized(self, owner_session: str, token: str | None, *, allow_released=False) -> dict[str, Any]:
        state = self._state()
        owner_hash = state.get('owner_session_hash') if self.authorization_mode == 'lease_token' else _owner(owner_session)
        return self._owned(owner_hash, token, allow_released=allow_released)

    def status(self, owner_session: str | None = None, control_token: str | None = None) -> dict[str, Any]:
        with self.lock_factory():
            state = self._state()
            mode = state.get('authorization_mode', 'sdk_session')
            pending_taxi = self._pending_taxi()
            return {'available': True, 'character': CHARACTER, 'state': state['state'],
                'generation': state['generation'], 'control_mode': mode,
                'owned_by_session': mode == 'sdk_session' and bool(owner_session)
                    and state.get('owner_session_hash') == _owner(owner_session),
                'owned_by_control_token': mode == self.authorization_mode == 'lease_token'
                    and state['state'] == 'active' and self._token_matches(state, control_token),
                **({'pending_taxi_operation_id': pending_taxi} if pending_taxi else {})}

    def require_owner(self, owner_session: str, token: str) -> dict[str, Any]:
        with self.lock_factory():
            state = self._authorized(owner_session, token)
            return {'character': CHARACTER, 'state': state['state'], 'generation': state['generation']}

    def take_over(self, owner_session: str, operation_id: str, *, resume_previous=True,
                  control_token: str | None = None) -> dict[str, Any]:
        with self.lifecycle_lock_factory():
            if self.authorization_mode == 'lease_token':
                return self._take_over_capability(owner_session, operation_id,
                    resume_previous=resume_previous, control_token=control_token)
            if control_token is not None:
                raise ControlError('unexpected_control_token')
            return self._take_over_transition(owner_session, operation_id, resume_previous=resume_previous)

    def _take_over_transition(self, owner_session: str, operation_id: str, *, resume_previous=True) -> dict[str, Any]:
        if type(resume_previous) is not bool:
            raise ControlError('invalid_resume_previous')
        owner_hash, operation_id = _owner(owner_session), _operation(operation_id)
        with self.lock_factory():
            record, fresh = self._new(operation_id, 'take_over', {'owner_session_hash': owner_hash,
                'resume_previous': bool(resume_previous)})
            if record.get('phase') == 'completed':
                state = self._state()
                return {**record['response'], 'replayed': True, 'lease_active': state['state'] == 'active'
                    and state.get('owner_session_hash') == owner_hash
                    and state.get('generation') == record['response'].get('generation')}
            state = self._state()
            if state['state'] == 'active' and state.get('owner_session_hash') == owner_hash:
                original = self._record(state['operation_id'])
                if not original or 'lease_token' not in original:
                    raise ControlError('lease_receipt_unavailable')
                return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'active',
                    'operation_id': operation_id, 'control_token': original['lease_token'],
                    'generation': state['generation'], 'controllers_stopped': True})
            if state['state'] != 'released':
                if state.get('owner_session_hash') != owner_hash:
                    raise ControlError('control_owned')
                if state['state'] != 'preparing' or state.get('operation_id') != operation_id:
                    raise ControlError('control_busy')
            else:
                prior = self.runtime.snapshot()
                token = secrets.token_hex(32)
                record['lease_token'] = token
                self._save(record)
                state = {'schema': CONTROL_SCHEMA, 'character': CHARACTER, 'state': 'preparing',
                    'owner_session_hash': owner_hash, 'token_hash': _hash(token),
                    'generation': state['generation'] + 1, 'operation_id': operation_id,
                    'prior_controllers': prior, 'resume_previous': bool(resume_previous)}
                _write(self.control_path, state)
        return self._activate(record, state)

    def _take_over_capability(self, owner_session: str, operation_id: str, *, resume_previous: bool,
                              control_token: str | None) -> dict[str, Any]:
        if type(resume_previous) is not bool:
            raise ControlError('invalid_resume_previous')
        initiator, operation_id = _owner(owner_session), _operation(operation_id)
        with self.lock_factory():
            state = self._state()
            existing = self._record(operation_id)
            if existing is not None:
                request = existing.get('request', {})
                same_lease = (state.get('authorization_mode') == 'lease_token'
                    and request.get('owner_session_hash') == state.get('owner_session_hash')
                    and request.get('generation') == state['generation'])
                original_retry = (same_lease and state.get('operation_id') == operation_id
                    and existing.get('initiator_session_hash') == initiator and control_token is None)
                if not (original_retry or same_lease and self._token_matches(state, control_token)):
                    raise ControlError('control_owned')
                if (existing.get('kind') != 'take_over' or request.get('authorization_mode') != 'lease_token'
                        or request.get('resume_previous') is not resume_previous):
                    raise ControlError('operation_id_conflict')
                record, _ = self._new(operation_id, 'take_over', request)
                if record.get('preparation_cancel') and record.get('phase') != 'completed':
                    raise ControlError('takeover_cancellation_pending')
                if state['state'] == 'active' and state.get('operation_id') == operation_id and record.get('phase') != 'completed':
                    if not self._token_matches(state, record.get('lease_token')):
                        raise ControlError('lease_receipt_unavailable')
                    return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'active',
                        'operation_id': operation_id, 'control_token': record['lease_token'],
                        'control_mode': 'lease_token', 'generation': state['generation'], 'controllers_stopped': True})
                if record.get('phase') == 'completed':
                    active = state['state'] == 'active'
                    response = dict(record['response']) if active else _safe_result(record['response'])
                    return {**response, 'replayed': True, 'lease_active': active}
                if state['state'] != 'preparing' or state.get('operation_id') != operation_id:
                    raise ControlError('control_busy')
            elif state['state'] != 'released':
                # The initial operation is the only token-less retry allowed to
                # return a capability. Knowing a session ID or a new UUID is not proof.
                if state.get('authorization_mode') != 'lease_token' or state['state'] != 'active' or not self._token_matches(state, control_token):
                    raise ControlError('control_owned')
                record, _ = self._new(operation_id, 'take_over', {
                    'owner_session_hash': state['owner_session_hash'], 'generation': state['generation'],
                    'authorization_mode': 'lease_token', 'resume_previous': resume_previous})
                record['initiator_session_hash'] = initiator
                return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'active',
                    'operation_id': operation_id, 'control_token': control_token,
                    'control_mode': 'lease_token', 'generation': state['generation'], 'controllers_stopped': True})
            else:
                if control_token is not None:
                    raise ControlError('unexpected_control_token')
                prior = self.runtime.snapshot()
                token, owner_hash = secrets.token_hex(32), _hash('lease:' + secrets.token_hex(32))
                generation = state['generation'] + 1
                record, _ = self._new(operation_id, 'take_over', {
                    'owner_session_hash': owner_hash, 'generation': generation,
                    'authorization_mode': 'lease_token', 'resume_previous': resume_previous})
                record.update(lease_token=token, initiator_session_hash=initiator)
                self._save(record)
                state = {'schema': CONTROL_SCHEMA, 'character': CHARACTER, 'state': 'preparing',
                    'authorization_mode': 'lease_token', 'owner_session_hash': owner_hash,
                    'token_hash': _hash(token), 'generation': generation, 'operation_id': operation_id,
                    'prior_controllers': prior, 'resume_previous': resume_previous}
                _write(self.control_path, state)
        return self._activate(record, state)

    def _activate(self, record: dict[str, Any], state: dict[str, Any]) -> dict[str, Any]:
        operation_id = record['operation_id']
        # Never hold the interlock while waiting for runners to observe stop.
        stop_failure = None
        try:
            self.runtime.stop_gracefully(state['prior_controllers'])
            stopped = self.runtime.proves_stopped()
        except Exception as exc:
            stopped = False
            code = getattr(exc, 'code', None)
            stop_failure = (code if isinstance(exc, ControlError) and code in {
                'runtime_identity_unavailable', 'runtime_stop_deadline_reached', 'windows_runtime_required',
                'unexpected_runner_python', 'unexpected_runner_configuration', 'unproven_runner_path',
                'control_file_missing'} else 'runtime_stop_unconfirmed')
        cooking_stopped = stopped and self._stop_native_cooking(record)
        with self.lock_factory():
            latest = self._record(operation_id)
            if latest and latest.get('phase') == 'completed':
                return {**latest['response'], 'replayed': True}
            if latest and latest.get('preparation_cancel'):
                raise ControlError('takeover_cancellation_pending')
            current = self._state()
            if current.get('operation_id') != operation_id or current['state'] != 'preparing':
                raise ControlError('takeover_superseded')
            if not stopped:
                record['phase'] = 'pending'
                record['response'] = {'available': False, 'character': CHARACTER, 'status': 'preparing',
                    'operation_id': operation_id, 'reason': 'controllers_not_confirmed_stopped',
                    **({'failure_code': stop_failure} if stop_failure else {})}
                self._save(record)
                return dict(record['response'])
            if not cooking_stopped:
                record.update(phase='pending', response={'available': False, 'character': CHARACTER,
                    'status': 'preparing', 'operation_id': operation_id,
                    'reason': 'native_cooking_stop_unconfirmed'})
                self._save(record)
                return dict(record['response'])
            current['state'] = 'active'
            _write(self.control_path, current)
            return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'active',
                'operation_id': operation_id, 'control_token': record['lease_token'],
                'control_mode': current.get('authorization_mode', 'sdk_session'),
                'generation': current['generation'], 'controllers_stopped': True})

    def hand_back(self, owner_session: str, token: str | None, operation_id: str, *, resume_previous=True,
                  _disconnect=False) -> dict[str, Any]:
        if self.authorization_mode == 'lease_token':
            with self.lifecycle_lock_factory():
                with self.lock_factory():
                    state = self._authorized(owner_session, token, allow_released=True)
                return self._release_transition(state['owner_session_hash'], token, operation_id,
                    resume_previous=resume_previous, expected_generation=state['generation'])
        return self._release(_owner(owner_session), token, operation_id,
            resume_previous=resume_previous, disconnect=_disconnect)

    def _release(self, owner_hash: str, token: str | None, operation_id: str, *, resume_previous: bool,
                 disconnect=False, operator=False, expected_generation: int | None = None) -> dict[str, Any]:
        with self.lifecycle_lock_factory():
            return self._release_transition(owner_hash, token, operation_id, resume_previous=resume_previous,
                disconnect=disconnect, operator=operator, expected_generation=expected_generation)

    def _release_transition(self, owner_hash: str, token: str | None, operation_id: str, *, resume_previous: bool,
                            disconnect=False, operator=False, expected_generation: int | None = None,
                            cooking_record: dict[str, Any] | None = None) -> dict[str, Any]:
        operation_id = _operation(operation_id)
        if type(resume_previous) is not bool:
            raise ControlError('invalid_resume_previous')
        with self.lock_factory():
            state = self._state()
            if expected_generation is not None and state['generation'] != expected_generation:
                raise ControlError('control_generation_changed')
            # Capability authorization precedes receipt creation and replay, so
            # an invalid or obsolete token cannot poison or reuse operation IDs.
            if not disconnect:
                state = self._owned(owner_hash, token, allow_released=True, operator=operator)
            elif state.get('authorization_mode', 'sdk_session') != 'sdk_session' or state.get('owner_session_hash') != owner_hash:
                return {'available': True, 'character': CHARACTER, 'status': 'not_owned'}
            request = {'owner_session_hash': owner_hash,
                'token_hash': _hash(token) if isinstance(token, str) else None,
                'resume_previous': resume_previous, 'disconnect': bool(disconnect), 'operator': bool(operator)}
            if expected_generation is not None:
                request['generation'] = expected_generation
            record, _ = self._new(operation_id, 'hand_back', request)
            if record.get('phase') == 'completed':
                return dict(record['response'])
            if state['state'] == 'released':
                if record.get('phase') == 'restoring' and resume_previous:
                    try:
                        restored = self.runtime.restore(state['prior_controllers'], operation_id=operation_id)
                        return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'released',
                            'operation_id': operation_id, 'restoration': restored})
                    except Exception:
                        raise ControlError('controller_restore_failed') from None
                return self._finish(record, {'available': True, 'character': CHARACTER, 'status': 'released',
                    'operation_id': operation_id, 'already_released': True})
            state['state'] = 'releasing'
            _write(self.control_path, state)
        stop_failure = None
        try:
            self.runtime.stop_gracefully(state['prior_controllers'])
            stopped = self.runtime.proves_stopped()
        except Exception as exc:
            stopped = False
            code = getattr(exc, 'code', None)
            stop_failure = (code if isinstance(exc, ControlError) and code in {
                'runtime_identity_unavailable', 'runtime_stop_deadline_reached', 'windows_runtime_required',
                'unexpected_runner_python', 'unexpected_runner_configuration', 'unproven_runner_path',
                'control_file_missing'} else 'runtime_stop_unconfirmed')
        cooking_stopped = stopped and self._stop_native_cooking(cooking_record if cooking_record is not None else record)
        with self.lock_factory():
            latest = self._record(operation_id)
            if latest and latest.get('phase') == 'completed':
                return dict(latest['response'])
            current = self._state()
            if current.get('generation') != state['generation'] or current['state'] != 'releasing':
                raise ControlError('handback_superseded')
            if not stopped:
                record.update(phase='pending', response={'available': False, 'character': CHARACTER,
                    'status': 'releasing', 'operation_id': operation_id,
                    'reason': 'controllers_not_confirmed_stopped',
                    **({'failure_code': stop_failure} if stop_failure else {})})
                self._save(record)
                return dict(record['response'])
            if not cooking_stopped:
                record.update(phase='pending', response={'available': False, 'character': CHARACTER,
                    'status': 'releasing', 'operation_id': operation_id,
                    'reason': 'native_cooking_stop_unconfirmed'})
                self._save(record)
                return dict(record['response'])
            record['phase'] = 'restoring'
            self._save(record)
            current['state'] = 'released'
            _write(self.control_path, current)
            try:
                restored = self.runtime.restore(current['prior_controllers'], operation_id=operation_id) if resume_previous else {'resumed': False}
                response = {'available': True, 'character': CHARACTER, 'status': 'released',
                    'operation_id': operation_id, 'restoration': restored}
            except Exception:
                response = {'available': False, 'character': CHARACTER, 'status': 'released',
                    'operation_id': operation_id, 'reason': 'controller_restore_failed'}
                record['response'] = response
                self._save(record)  # Keep restoring retryable under the same UUID.
                return dict(response)
            return self._finish(record, response)

    def session_closed(self, owner_session: str, operation_id: str | None = None, *,
                       takeover_operation_id: str | None = None) -> dict[str, Any]:
        """Cancel only this SDK's ungranted preparation; active capabilities survive."""
        initiator = _owner(owner_session)
        target = _operation(takeover_operation_id) if takeover_operation_id is not None else None
        correlation = {'takeover_operation_id': target} if target is not None else {}
        # Preserve strict stdio disconnect behavior and its generation guard.
        with self.lock_factory():
            initial = self._state()
            strict = initial.get('authorization_mode', 'sdk_session') != 'lease_token'
            if strict:
                if target is not None or initial.get('owner_session_hash') != initiator or initial['state'] == 'released':
                    return {'available': True, 'character': CHARACTER, 'status': 'not_owned', **correlation}
                release_id = operation_id or str(uuid.uuid5(uuid.NAMESPACE_URL,
                    'presence-mcp-disconnect:' + initiator + ':' + str(initial['generation'])))
        if strict:
            return self._release(initiator, None, release_id,
                resume_previous=initial.get('resume_previous', True), disconnect=True,
                expected_generation=initial['generation'])
        with self.lifecycle_lock_factory():
            with self.lock_factory():
                state = self._state()
                capability = state.get('authorization_mode', 'sdk_session') == 'lease_token'
                if not capability:
                    return {'available': True, 'character': CHARACTER, 'status': 'not_owned', **correlation}
                else:
                    retained = {'available': True, 'character': CHARACTER, 'status': 'lease_retained',
                        'control_mode': 'lease_token', **correlation}
                    # Recheck after the lifecycle lock: a close racing activation
                    # must not hand back an active visit, even to its initiator.
                    if state['state'] == 'active' or target is not None and target != state.get('operation_id'):
                        return retained
                    original = self._record(state.get('operation_id'))
                    request = original.get('request', {}) if isinstance(original, dict) else {}
                    token = original.get('lease_token') if isinstance(original, dict) else None
                    if (not original or original.get('kind') != 'take_over'
                            or original.get('initiator_session_hash') != initiator):
                        return retained
                    if (request.get('authorization_mode') != 'lease_token'
                            or request.get('owner_session_hash') != state['owner_session_hash']
                            or request.get('generation') != state['generation']
                            or type(request.get('resume_previous')) is not bool
                            or request['resume_previous'] is not state.get('resume_previous')
                            or not self._token_matches(state, token)):
                        raise ControlError('lease_receipt_unavailable')
                    release_id = str(uuid.uuid5(uuid.NAMESPACE_URL, 'presence-mcp-cancel-preparation:'
                        + state['owner_session_hash'] + ':' + str(state['generation']) + ':' + original['operation_id']))
                    marker = {'operation_id': release_id, 'generation': state['generation'],
                        'initiator_session_hash': initiator}
                    previous = original.get('preparation_cancel')
                    if previous is None:
                        if state['state'] != 'preparing' or original.get('phase') == 'completed':
                            return retained
                        original['preparation_cancel'] = marker
                        self._save(original)  # Prevent activation after a cleanup-worker interruption.
                    elif previous != marker or state['state'] not in {'preparing', 'releasing', 'released'}:
                        raise ControlError('invalid_preparation_cancellation')
            # No visit was granted: undo the pause. resume_previous:false only
            # governs a successful visit's handback, not failed preparation.
            cleanup = self._release_transition(state['owner_session_hash'], token, release_id,
                resume_previous=True, operator=True,
                expected_generation=state['generation'], cooking_record=original)
            with self.lock_factory():
                current = self._state()
                latest = self._record(original['operation_id'])
                if (current.get('generation') != state['generation']
                        or current.get('operation_id') != original['operation_id']
                        or not latest or latest.get('preparation_cancel') != marker):
                    raise ControlError('preparation_cancellation_superseded')
                response = {'available': False, 'character': CHARACTER, 'status': 'cancelled',
                    'operation_id': original['operation_id'], 'generation': state['generation'],
                    'reason': 'takeover_preparation_cancelled', 'cleanup_operation_id': release_id,
                    'cleanup_status': cleanup.get('status'), 'restoration_confirmed': cleanup.get('available') is True}
                if cleanup.get('reason'):
                    response['cleanup_reason'] = cleanup['reason']
                self._finish(latest, response)
            return _safe_result({**cleanup, 'status': ('preparation_cancelled'
                if cleanup.get('status') == 'released' else 'preparation_cancellation_pending'),
                'takeover_operation_id': original['operation_id'], 'generation': state['generation'],
                'cleanup_operation_id': release_id, 'cleanup_status': cleanup.get('status')})

    def control(self, action: str, owner_session: str | None = None, operation_id: str | None = None, control_token: str | None = None,
                resume_previous: bool = True) -> dict[str, Any]:
        if action == 'status':
            return self.status(owner_session, control_token)
        if type(resume_previous) is not bool:
            raise ControlError('invalid_resume_previous')
        if action == 'take_over':
            return self.take_over(owner_session, operation_id, resume_previous=resume_previous,
                control_token=control_token)
        if action == 'hand_back':
            return self.hand_back(owner_session, control_token, operation_id, resume_previous=resume_previous)
        raise ControlError('invalid_control_action')

    def recover(self, *, resume_previous: bool = False, expected_generation: int | None = None) -> dict[str, Any]:
        """Local operator CLI only; never registered as a public MCP operation."""
        if expected_generation is not None and (type(expected_generation) is not int or expected_generation < 1):
            raise ControlError('invalid_expected_generation')
        with self.lifecycle_lock_factory():
            with self.lock_factory():
                state = self._state()
                if expected_generation is not None and state['generation'] != expected_generation:
                    raise ControlError('control_generation_changed')
                if state['generation'] == 0:
                    return {'available': True, 'character': CHARACTER, 'status': 'released'}
                operation_id = str(uuid.uuid5(uuid.NAMESPACE_URL,
                    'presence-mcp-recover:' + state['owner_session_hash'] + ':' + str(state['generation'])))
                recovery = self._record(operation_id)
                if state['state'] == 'released' and recovery is None:
                    return {'available': True, 'character': CHARACTER, 'status': 'released'}
                original = self._record(state['operation_id'])
                token = original.get('lease_token') if original else None
                if (not original or original.get('kind') != 'take_over'
                        or original.get('request', {}).get('owner_session_hash') != state['owner_session_hash']
                        or original.get('phase') == 'completed'
                            and original.get('response', {}).get('generation') != state['generation']
                        or state.get('authorization_mode') == 'lease_token'
                            and original.get('request', {}).get('generation') != state['generation']
                        or not self._token_matches(state, token)):
                    raise ControlError('lease_receipt_unavailable')
                if recovery is not None:
                    resume_previous = recovery.get('request', {}).get('resume_previous')
            return self._release_transition(state['owner_session_hash'], token, operation_id,
                resume_previous=resume_previous, operator=True, expected_generation=state['generation'])

    def act(self, owner_session: str, control_token: str, operation_id: str, action: dict[str, Any],
            observed_sequence: int | None = None) -> dict[str, Any]:
        owner_hash, operation_id = _owner(owner_session), _operation(operation_id)
        try:
            wire = normalize_action(action)
        except (ValueError, TypeError, OverflowError):
            raise ControlError('invalid_action') from None
        if observed_sequence is not None and (type(observed_sequence) is not int or not 0 <= observed_sequence <= 2**53 - 1):
            raise ControlError('invalid_observed_sequence')
        if not isinstance(control_token, str) or not _TOKEN.fullmatch(control_token):
            raise ControlError('invalid_control_token')
        with self.lock_factory():
            state = self._authorized(owner_session, control_token)
            owner_hash = state['owner_session_hash']
            request = {'owner_session_hash': owner_hash,
                'token_hash': _hash(control_token), 'action': wire, 'observed_sequence': observed_sequence}
            if self.authorization_mode == 'lease_token':
                request.update(authorization_mode='lease_token', generation=state['generation'])
            pending_taxi = self._pending_taxi()
            if pending_taxi and self._record(operation_id) is None:
                pending_result = (self._record(pending_taxi) or {}).get('response', {}).get('result', {})
                safe = wire['type'] == 'say' or (wire['type'] == 'loot_roll'
                    and pending_result.get('status') == 'accepted' and pending_result.get('phase') == 'in_flight')
                if not safe:
                    raise ControlError('taxi_start_unresolved')
            mail_claim = wire['type'] == 'mail_take_item'
            mail = mail_fence = None
            mail_binding = None
            if mail_claim and self._record(operation_id) is None:
                mail, mail_fence = self._mail_support()
                if mail_fence.load() is not None:
                    raise ControlError('mail_take_unconfirmed')
                current = self.client.observe(CHARACTER)
                if not isinstance(current, dict):
                    raise ControlError('mail_state_unavailable')
                current = {**current, '_fresh': True}
                error = mail.mail_action_error(wire, current)
                if error:
                    raise ControlError(error)
                mail_binding = next(row for row in mail.mail_bindings(current)
                    if row[:4] == [wire['type'], wire['target_guid'], wire['mail_id'], wire['item_guid']])
            bank_transfer = wire['type'] in {'bank_deposit', 'bank_withdraw'}
            bank = fence = None
            dispatch = wire
            if bank_transfer and self._record(operation_id) is None:
                bank, fence = self._bank_support()
                if fence.load() is not None:
                    raise ControlError('bank_transfer_unconfirmed')
                current = self.client.observe(CHARACTER)
                if not isinstance(current, dict):
                    raise ControlError('bank_state_unavailable')
                current = {**current, '_fresh': True}
                error = bank.bank_action_error(wire, current)
                if error:
                    raise ControlError(error)
                count = next(row[3] for row in bank.bank_bindings(current)
                    if row[:3] == [wire['type'], wire['target_guid'], wire['item_guid']])
                dispatch = {**wire, 'count': count}
            record, fresh = self._new(operation_id, 'action', request)
            if not fresh:
                return _safe_result(record.get('response') or {'available': True, 'character': CHARACTER,
                    'operation_id': operation_id, 'request_id': operation_id, 'status': 'unknown',
                    'outcome_uncertain': True})
            record.update(phase='dispatching', generation=state['generation'])
            speech = {'v': 1, 'origin': 'mcp', 'provider': None, 'model': None} if wire['type'] == 'say' else None
            if speech is not None:
                record['speech_provenance'] = speech
            if mail_claim:
                record.update(mail_expected_item_id=mail_binding[4], mail_expected_count=mail_binding[5])
            if bank_transfer:
                record.update(bank_dispatch_action=dispatch, bank_expected_count=dispatch['count'])
            self._save(record)  # Persist before sending. A crash can never authorize a resend.
            if bank_transfer and not fence.begin(operation_id, {'action_type': dispatch['type'],
                    'banker_guid': dispatch['target_guid'], 'item_guid': dispatch['item_guid'], 'count': dispatch['count']}):
                return self._finish(record, {'available': False, 'character': CHARACTER,
                    'operation_id': operation_id, 'request_id': operation_id, 'status': 'failed',
                    'action_type': wire['type'], 'error': 'bank_fence_unavailable', 'outcome_uncertain': False})
            if mail_claim and not mail_fence.begin(operation_id, {'action_type': wire['type'],
                    'mailbox_guid': wire['target_guid'], 'mail_id': wire['mail_id'], 'item_guid': wire['item_guid'],
                    'item_id': mail_binding[4], 'count': mail_binding[5]}):
                return self._finish(record, {'available': False, 'character': CHARACTER,
                    'operation_id': operation_id, 'request_id': operation_id, 'status': 'failed',
                    'action_type': wire['type'], 'error': 'mail_fence_unavailable', 'outcome_uncertain': False})
            try:
                result = self.client.execute(CHARACTER, dispatch, request_id=operation_id,
                    observed_sequence=observed_sequence,
                    **({'speech_provenance': speech} if speech is not None else {}))
                if not isinstance(result, dict):
                    raise ControlError('invalid_response')
                if wire['type'] == 'taxi_start' and not self._taxi_valid_result(record, result):
                    raise ControlError('invalid_response')
                if wire['type'] == 'resurrection_respond' and not self._resurrection_valid_result(record, result):
                    raise ControlError('invalid_response')
                if wire['type'] == 'craft_recipe' and not self._craft_valid_result(record, result):
                    raise ControlError('invalid_response')
                response = {'available': True, 'character': CHARACTER, 'operation_id': operation_id,
                    'request_id': operation_id, 'action_type': wire['type'], 'status': result.get('status', 'unknown'),
                    'result': result, 'outcome_uncertain': result.get('status') not in {'accepted', 'completed', 'failed'}}
                if wire['type'] in {'taxi_start', 'resurrection_respond'} and result.get('phase') == 'outcome_unknown':
                    response['outcome_uncertain'] = True
                if mail_claim:
                    if self._mail_known(record, result):
                        response['outcome_uncertain'] = False
                    else:
                        response.update(status='unknown', outcome_uncertain=True, error='mail_take_unconfirmed')
                if bank_transfer:
                    if self._bank_known(record, result):
                        response['outcome_uncertain'] = False
                    else:
                        response.update(status='unknown', outcome_uncertain=True, error='bank_transfer_unconfirmed')
            except Exception as error:
                code = getattr(error, 'code', 'bridge_error')
                if not isinstance(code, str) or not re.fullmatch('[a-z0-9_]{1,64}', code):
                    code = 'bridge_error'
                uncertain = code in _UNCERTAIN or code == 'bridge_error'
                response = {'available': False, 'character': CHARACTER, 'operation_id': operation_id,
                    'request_id': operation_id, 'action_type': wire['type'],
                    'status': 'unknown' if uncertain else 'failed', 'error': code, 'outcome_uncertain': uncertain}
                if (wire['type'] == 'taxi_start' and code == 'autorun_execution_reserved'
                        and isinstance(error, BridgeError) and error.request_id == operation_id):
                    response['resolution'] = 'original_request_rejected'
                if mail_claim:
                    known = (isinstance(error, BridgeError) and error.request_id == operation_id
                        and code in mail.MAIL_REJECTIONS and mail_fence.clear(operation_id))
                    response.update(status='failed' if known else 'unknown', outcome_uncertain=not known)
                if bank_transfer:
                    known = code in bank.BANK_REJECTIONS and fence.clear(operation_id)
                    response.update(status='failed' if known else 'unknown', outcome_uncertain=not known)
                interventions = getattr(error, 'guard_interventions', None)
                if isinstance(interventions, list):
                    response['guard_interventions'] = [item for item in interventions if isinstance(item, dict)
                        and item.get('request_id') == operation_id and item.get('action_type') == wire['type']]
            return self._finish(record, response)

    def action_result(self, operation_id: str) -> dict[str, Any]:
        operation_id = _operation(operation_id)
        with self.lock_factory():
            record = self._record(operation_id)
            if not record:
                raise ControlError('unknown_operation')
            response = record.get('response')
            if record['kind'] != 'action':
                return _safe_result(response or {'available': True, 'character': CHARACTER,
                    'operation_id': operation_id, 'status': 'pending'})
            taxi_pending = (record.get('request', {}).get('action', {}).get('type') == 'taxi_start'
                and not self._taxi_terminal(record))
            if response and response.get('status') not in {'accepted', 'unknown'} and not taxi_pending:
                return _safe_result(response)
            try:
                polled = self.client.action_result(CHARACTER, operation_id)
                envelope = polled.get('response') if isinstance(polled, dict) else None
                if (not isinstance(envelope, dict) or polled.get('request_id') != operation_id
                        or type(envelope.get('v')) is not int or envelope['v'] != 1
                        or envelope.get('id') != operation_id or envelope.get('op') != 'action'
                        or envelope.get('character') != CHARACTER or type(envelope.get('ok')) is not bool):
                    raise ControlError('mismatched_action_result')
                action_type = record['request']['action']['type']
                if action_type == 'mail_take_item':
                    mail, fence = self._mail_support()
                    result = envelope.get('result')
                    known = envelope['ok'] is True and self._mail_known(record, result)
                    error = envelope.get('error')
                    rejected = (envelope['ok'] is False and result == {} and isinstance(error, dict)
                        and error.get('code') in mail.MAIL_REJECTIONS
                        and error.get('status', 'failed') == 'failed'
                        and error.get('request_id', operation_id) == operation_id
                        and error.get('action_type', action_type) == action_type
                        and all(key not in error or error[key] is False
                            for key in ('pending', 'fenced', 'outcome_uncertain'))
                        and all(key not in envelope or envelope[key] is False
                            for key in ('pending', 'fenced', 'outcome_uncertain'))
                        and fence.clear(operation_id))
                    resolved = {'available': True, 'character': CHARACTER, 'operation_id': operation_id,
                        'request_id': operation_id, 'action_type': action_type,
                        'status': result['status'] if known else 'failed' if rejected else 'unknown',
                        'outcome_uncertain': not (known or rejected),
                        'result': result if isinstance(result, dict) else {}, 'resolution': 'original_request_result'}
                    if not known:
                        resolved['error'] = error if rejected else 'mail_take_unconfirmed'
                    return _safe_result(self._finish(record, resolved))
                if action_type in {'bank_deposit', 'bank_withdraw'}:
                    bank, fence = self._bank_support()
                    result = envelope.get('result')
                    known = envelope['ok'] is True and self._bank_known(record, result)
                    error = envelope.get('error') if isinstance(envelope.get('error'), dict) else {}
                    rejected = (not envelope['ok'] and error.get('code') in bank.BANK_REJECTIONS
                        and error.get('outcome_uncertain') is not True and fence.clear(operation_id))
                    resolved = {'available': True, 'character': CHARACTER, 'operation_id': operation_id,
                        'request_id': operation_id, 'action_type': action_type,
                        'status': result['status'] if known else 'failed' if rejected else 'unknown',
                        'outcome_uncertain': not (known or rejected),
                        'result': result if isinstance(result, dict) else {}, 'resolution': 'original_request_result'}
                    if not known:
                        resolved['error'] = error if rejected else 'bank_transfer_unconfirmed'
                    return _safe_result(self._finish(record, resolved))
                # The early autorun guard runs before craft dispatch, so this
                # one rejection has no fabricated recipe/output receipt. Only
                # the exact original false envelope with an empty result proves
                # rejection; contradictory or unknown replies stay unresolved.
                error = envelope.get('error')
                if (action_type == 'craft_recipe' and envelope['ok'] is False
                        and envelope.get('result') == {} and isinstance(error, dict)
                        and error.get('code') == 'autorun_execution_reserved'
                        and error.get('status', 'failed') == 'failed'
                        and error.get('request_id', operation_id) == operation_id
                        and error.get('action_type', action_type) == action_type
                        and all(key not in error or error[key] is False
                            for key in ('pending', 'fenced', 'outcome_uncertain'))
                        and all(key not in envelope or envelope[key] is False
                            for key in ('pending', 'fenced', 'outcome_uncertain'))):
                    return _safe_result(self._finish(record, {
                        'available': True, 'character': CHARACTER, 'operation_id': operation_id,
                        'request_id': operation_id, 'action_type': action_type, 'status': 'failed',
                        'outcome_uncertain': False, 'error': {'code': 'autorun_execution_reserved'},
                        'result': {}, 'resolution': 'original_request_rejected'}))
                # Taxi/resurrection rejections carry their exact terminal identity
                # in result even when the normal game envelope is unsuccessful.
                bound_result = action_type in {'taxi_start', 'resurrection_respond', 'craft_recipe'}
                result = envelope.get('result') if envelope['ok'] or bound_result else envelope.get('error')
                if not isinstance(result, dict) or result.get('request_id', operation_id) != operation_id:
                    raise ControlError('mismatched_action_result')
                if action_type == 'taxi_start' and not self._taxi_valid_result(record, result):
                    raise ControlError('mismatched_action_result')
                if action_type == 'resurrection_respond' and not self._resurrection_valid_result(record, result):
                    raise ControlError('mismatched_action_result')
                if action_type == 'craft_recipe' and not self._craft_valid_result(record, result):
                    raise ControlError('mismatched_action_result')
                if action_type == 'craft_recipe' and envelope['ok'] is not (result['status'] != 'failed'):
                    raise ControlError('mismatched_action_result')
                if result.get('action_type', action_type) != action_type:
                    raise ControlError('mismatched_action_result')
                if isinstance(result.get('guard_interventions'), list):
                    result = {**result, 'guard_interventions': [item for item in result['guard_interventions']
                        if isinstance(item, dict) and item.get('request_id') == operation_id
                        and item.get('action_type') == action_type and item.get('attribution') == 'synchronous_action']}
                status = result.get('status', 'failed' if not envelope['ok'] else 'unknown')
                resolved = {'available': True, 'character': CHARACTER, 'operation_id': operation_id,
                    'request_id': operation_id, 'action_type': action_type,
                    'status': status, 'outcome_uncertain': status not in {'accepted', 'completed', 'failed'},
                    'result': result, 'resolution': 'original_request_result'}
                if bound_result and result.get('phase') == 'outcome_unknown':
                    resolved['outcome_uncertain'] = True
                if not envelope['ok']:
                    error = envelope.get('error', result) if bound_result else result
                    if isinstance(error, dict) and isinstance(error.get('guard_interventions'), list):
                        error = {**error, 'guard_interventions': [item for item in error['guard_interventions']
                            if isinstance(item, dict) and item.get('request_id') == operation_id
                            and item.get('action_type') == action_type
                            and item.get('attribution') == 'synchronous_action']}
                    resolved['error'] = error
                return _safe_result(self._finish(record, resolved))
            except Exception:
                return {**_safe_result(response or {}), 'available': False, 'character': CHARACTER,
                    'operation_id': operation_id, 'request_id': operation_id,
                    'status': response.get('status', 'unknown') if response else 'unknown',
                    'outcome_uncertain': True, 'resolution_error': 'original_result_unavailable'}


class PresenceRuntimeAdapter:
    """Fixed local runners; no PID kills and no credential values in receipts."""
    def __init__(self, presence_root: Path = PRESENCE_ROOT, *, inventory=None, credentials=None,
                 fingerprint=None, sleep=time.sleep, stop_timeout: float = 45.0) -> None:
        self.root = Path(presence_root)
        self.inventory = inventory or self._inventory
        self.credentials = credentials or self._credentials
        self.fingerprint = fingerprint or self._fingerprint
        self.sleep, self.stop_timeout = sleep, stop_timeout
        self._stop_deadline = None
        self._inventory_deadline = None

    def _paths(self, lane):
        prefix = 'runtime-game-player' + ('-social' if lane == 'social' else '')
        backend = self.root / 'backend'
        return {'config': self.root / 'local' / ('game_player_social.config.json' if lane == 'social' else 'game_player.config.json'),
            'control': backend / 'data' / (prefix+'-control.json'),
            'state': backend / 'data' / (prefix+'-state.json'),
            'status': backend / 'data' / (prefix+'-status.json'),
            'ledger': backend / 'data' / (prefix+'-ledger.jsonl'),
            'script': backend / 'tools' / ('game_player_modes/social/game_player_social.py' if lane == 'social' else 'game_player.py')}

    def _inventory(self):
        if os.name != 'nt':
            raise ControlError('windows_runtime_required')
        script = "$ErrorActionPreference='Stop'; $p=@(Get-CimInstance Win32_Process -Filter \"Name='python.exe' OR Name='pythonw.exe' OR Name='py.exe'\" | Select-Object ProcessId,ParentProcessId,CommandLine,ExecutablePath); ConvertTo-Json -InputObject @($p) -Compress"
        env = {key: value for key, value in os.environ.items() if key.casefold() != 'psmodulepath'}
        timeout = 5.0
        if self._inventory_deadline is not None:
            timeout = min(timeout, self._inventory_deadline - time.monotonic())
            if timeout <= 0:
                raise ControlError('runtime_stop_deadline_reached')
        result = subprocess.run(['powershell.exe', '-NoLogo', '-NoProfile', '-NonInteractive', '-Command', script],
            capture_output=True, text=True, check=True, timeout=timeout, env=env, creationflags=subprocess.CREATE_NO_WINDOW)
        rows = json.loads(result.stdout)
        if not isinstance(rows, list):
            raise ControlError('runtime_identity_unavailable')
        found = []
        for row in rows:
            if not isinstance(row, dict):
                raise ControlError('runtime_identity_unavailable')
            text = row.get('CommandLine')
            executable = row.get('ExecutablePath')
            if not isinstance(text, str) or not text or not isinstance(executable, str) or not executable:
                raise ControlError('runtime_identity_unavailable')
            args = self._argv(text)
            lane = self.classify_process(args, executable)
            if lane:
                pid = row.get('ProcessId')
                if type(pid) is not int or pid <= 0:
                    raise ControlError('runtime_identity_unavailable')
                found.append({'lane': lane, 'pid': pid, 'parent_pid': row.get('ParentProcessId'),
                    'redirector': self._same_path(executable, self.root / 'backend/.venv/Scripts/python.exe'),
                    'argv': args})
        return self.collapse_redirectors(found)

    @staticmethod
    def collapse_redirectors(rows):
        """One exact venv redirector/base-child pair is one Popen-owned runner."""
        by_pid = {row['pid']: row for row in rows}
        groups = {}
        for row in rows:
            parent = by_pid.get(row.get('parent_pid'))
            paired = (not row['redirector'] and parent is not None and parent['redirector']
                and parent['lane'] == row['lane'] and parent['argv'][1:] == row['argv'][1:])
            root = parent['pid'] if paired else row['pid']
            group = groups.setdefault((row['lane'], root), {'lane': row['lane'], 'pid': root, 'member_pids': []})
            group['member_pids'].append(row['pid'])
        return list(groups.values())

    @staticmethod
    def _argv(text):
        import ctypes
        from ctypes import wintypes
        shell = ctypes.WinDLL('shell32', use_last_error=True)
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        shell.CommandLineToArgvW.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_int)]
        shell.CommandLineToArgvW.restype = ctypes.POINTER(wintypes.LPWSTR)
        kernel.LocalFree.argtypes = [wintypes.HLOCAL]
        kernel.LocalFree.restype = wintypes.HLOCAL
        count = ctypes.c_int()
        values = shell.CommandLineToArgvW(text, ctypes.byref(count))
        if not values:
            raise ControlError('runtime_identity_unavailable')
        try:
            return [values[index] for index in range(count.value)]
        finally:
            kernel.LocalFree(ctypes.cast(values, wintypes.HLOCAL))

    @staticmethod
    def _same_path(value, expected):
        return isinstance(value, str) and str(Path(value).resolve()).casefold() == str(Path(expected).resolve()).casefold()

    def _runtime_executable(self, executable):
        """Windows venv redirectors may execute their configured base interpreter."""
        venv = self.root / 'backend/.venv'
        if self._same_path(executable, venv / 'Scripts/python.exe'):
            return True
        try:
            fields = {}
            for line in _plain(venv / 'pyvenv.cfg').read_text(encoding='utf-8').splitlines():
                key, separator, value = line.partition('=')
                if separator:
                    fields[key.strip().casefold()] = value.strip()
            home = Path(fields['home'])
            base = Path(fields.get('executable') or home / 'python.exe')
            return (base.name.casefold() == 'python.exe' and base.is_file()
                and self._same_path(str(base.parent), home) and self._same_path(executable, base))
        except (OSError, KeyError, ValueError):
            return False

    def classify_process(self, args, executable):
        """Exact argv proof, never a path found inside a string or arbitrary argument."""
        if not isinstance(args, list) or len(args) < 2 or any(not isinstance(arg, str) for arg in args):
            raise ControlError('runtime_identity_unavailable')
        offset = 1
        while offset < len(args) and args[offset] in {'-u', '-B', '-E', '-I', '-s', '-S', '-O', '-OO', '-q'}:
            offset += 1
        if offset >= len(args):
            return None
        for lane in ('full', 'social'):
            paths = self._paths(lane)
            module = 'tools.game_player_modes.social.game_player_social' if lane == 'social' else 'tools.game_player'
            direct = self._same_path(args[offset], paths['script'])
            module_run = args[offset:offset+2] == ['-m', module]
            if not direct and Path(args[offset]).name.casefold() == paths['script'].name.casefold():
                raise ControlError('unproven_runner_path')
            if not direct and not module_run:
                continue
            python = self.root / 'backend/.venv/Scripts/python.exe'
            argv_identity = self._same_path(args[0], python) or (
                not self._same_path(executable, python) and self._same_path(args[0], executable))
            if not self._runtime_executable(executable) or not argv_identity:
                raise ControlError('unexpected_runner_python')
            tail = args[offset+2:] if module_run else args[offset+1:]
            if tail.count('--config') != 1:
                raise ControlError('unexpected_runner_configuration')
            for key in ('config', 'control', 'status', 'ledger'):
                flag = '--' + key
                if flag not in tail:
                    if key == 'config':
                        raise ControlError('unexpected_runner_configuration')
                    continue
                offset = tail.index(flag)
                if tail.count(flag) != 1 or offset + 1 >= len(tail) or not self._same_path(tail[offset + 1], paths[key]):
                    raise ControlError('unexpected_runner_configuration')
            return lane
        return None

    def snapshot(self):
        inventory = self.inventory()
        result = {}
        for lane in ('full', 'social'):
            paths = self._paths(lane)
            raw = _plain(paths['control']).read_bytes()
            flags = _strict(raw)
            if not isinstance(flags, dict) or any(type(flags.get(key)) is not bool for key in ('paused', 'stop')):
                raise ControlError('invalid_prior_controls')
            config = _plain(paths['config']).read_bytes()
            config_value = _strict(config)
            if not isinstance(config_value, dict):
                raise ControlError('invalid_prior_config')
            session = config_value.get('session_state')
            managed = (config_value.get('game_backend') == 'azerothcore' and isinstance(session, dict)
                and str(session.get('controlled_character', '')).casefold() == CHARACTER.casefold())
            running = any(row['lane'] == lane for row in inventory)
            if running and not managed:
                raise ControlError('unrelated_controller_running')
            result[lane] = {'running': running, 'managed': managed,
                'paused': flags['paused'], 'stop': flags['stop'],
                'control_bytes': base64.b64encode(raw).decode('ascii'),
                'config_sha256': hashlib.sha256(config).hexdigest()}
        return result

    def stop_gracefully(self, prior):
        deadline = self._stop_deadline = time.monotonic() + self.stop_timeout
        try:
            for lane in ('full', 'social'):
                if not prior[lane]['managed']:
                    continue
                path = self._paths(lane)['control']
                current = _read(path)
                if current is None:
                    raise ControlError('control_file_missing')
                _write(path, {**current, 'stop': True})
            while time.monotonic() < deadline:
                if not self._stop_inventory(deadline):
                    return
                self.sleep(min(.1, max(0., deadline - time.monotonic())))
        except BaseException:
            self._stop_deadline = None
            raise

    def _stop_inventory(self, deadline):
        while True:
            if time.monotonic() >= deadline:
                raise ControlError('runtime_stop_deadline_reached')
            try:
                self._inventory_deadline = deadline
                rows = self.inventory()
                if not isinstance(rows, list):
                    raise ControlError('runtime_identity_unavailable')
                if time.monotonic() >= deadline:
                    raise ControlError('runtime_stop_deadline_reached')
                return rows
            except ControlError as exc:
                if exc.code != 'runtime_identity_unavailable' or time.monotonic() >= deadline:
                    raise
            except (OSError, UnicodeError, json.JSONDecodeError, subprocess.CalledProcessError, subprocess.TimeoutExpired):
                if time.monotonic() >= deadline:
                    raise
            finally:
                self._inventory_deadline = None
            self.sleep(min(.1, max(0., deadline - time.monotonic())))

    def proves_stopped(self):
        deadline = self._stop_deadline
        try:
            if deadline is None:
                rows = self.inventory()
                if not isinstance(rows, list):
                    raise ControlError('runtime_identity_unavailable')
                return not rows
            if time.monotonic() >= deadline:
                return False
            return not self._stop_inventory(deadline)
        finally:
            # The deadline belongs only to this stop/proof pair, never the lease.
            self._stop_deadline = None

    def _credentials(self, config):
        backend = str(self.root / 'backend')
        if backend not in sys.path:
            sys.path.insert(0, backend)
        from app.db import SessionLocal
        from app.routes_runtime import _game_player_provider_env
        with SessionLocal() as db:
            provider = str(config.get('provider') or 'openai')
            social_provider = str(config.get('social_provider') or provider)
            return _game_player_provider_env(db, provider, social_provider)

    def _fingerprint(self, config):
        backend = str(self.root / 'backend')
        if backend not in sys.path:
            sys.path.insert(0, backend)
        from app.game_player_runtime_service import _game_player_config_fingerprint
        return _game_player_config_fingerprint(config)

    def restore(self, prior, *, operation_id):
        result = {}
        for lane in ('full', 'social'):
            paths, intended = self._paths(lane), prior[lane]
            if not intended['managed']:
                result[lane] = 'unchanged'
                continue
            config_raw = _plain(paths['config']).read_bytes()
            if hashlib.sha256(config_raw).hexdigest() != intended['config_sha256']:
                raise ControlError('prior_config_changed')
            control_raw = base64.b64decode(intended['control_bytes'], validate=True)
            flags = _strict(control_raw)
            if intended['running'] and not intended['stop']:
                existing = [row for row in self.inventory() if row['lane'] == lane]
                if existing:
                    state = _read(paths['state']) or {}
                    if (len(existing) == 1 and state.get('pid') == existing[0]['pid']
                            and state.get('mcp_handback_operation_id') == operation_id):
                        result[lane] = 'already_restored'
                        continue
                    raise ControlError('unexpected_existing_runner')
                _write_bytes(paths['control'], control_raw)  # Exact paused state exists before spawning.
                config = _strict(config_raw)
                env = {**os.environ, **self.credentials(config)}
                fingerprint = self.fingerprint(config)
                python = _plain(self.root / 'backend/.venv/Scripts/python.exe')
                if not python.is_file():
                    raise ControlError('runtime_python_missing')
                cmd = [str(python), str(paths['script']), '--config', str(paths['config']),
                    '--control', str(paths['control']), '--status', str(paths['status']), '--ledger', str(paths['ledger'])]
                proc = subprocess.Popen(cmd, cwd=str(self.root / 'backend'), env=env,
                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
                _write(paths['state'], {'pid': proc.pid, 'started_at': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()),
                    'mcp_handback_operation_id': operation_id,
                    'config_fingerprint': fingerprint,
                    'command': cmd, 'config_path': str(paths['config']), 'control_path': str(paths['control']),
                    'status_path': str(paths['status']), 'ledger_path': str(paths['ledger'])})
                result[lane] = 'paused' if flags['paused'] else 'running'
            else:
                _write_bytes(paths['control'], control_raw)
                result[lane] = 'stopped'
        return result


def default_manager(client, *, authorization_mode: str = 'sdk_session') -> McpControlManager:
    if client is None:
        from .client import Client
        client = Client()  # Inert construction: credentials/transport are resolved only on a call.
    return McpControlManager(client=client, authorization_mode=authorization_mode,
        stop_crafting_on_transition=True)


def main(argv=None) -> int:
    import argparse
    parser = argparse.ArgumentParser(description='Local operator recovery for the fixed Vesper MCP lease.')
    parser.add_argument('--recover', action='store_true', required=True)
    parser.add_argument('--expected-generation', type=int, help='Refuse recovery if the lease generation has changed.')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--resume-previous', action='store_true', help='Explicitly restore prior autonomous intent.')
    group.add_argument('--leave-stopped', action='store_true', help='Release ownership and keep runners stopped (default).')
    args = parser.parse_args(argv)
    try:
        result = default_manager(None).recover(resume_previous=args.resume_previous,
            expected_generation=args.expected_generation)
        print(json.dumps(result, ensure_ascii=False))
        return 0 if result.get('available') else 1
    except Exception as error:
        code = error.code if isinstance(error, ControlError) else 'recovery_unavailable'
        print(json.dumps({'available': False, 'character': CHARACTER, 'error': code}))
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
