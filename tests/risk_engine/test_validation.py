"""Strict Phase 8 provenance and metadata failure-path tests."""

from __future__ import annotations

import pytest

from app.risk_engine.exceptions import RiskInputError
from app.risk_engine.validation import RiskInputValidator
from tests.risk_engine.helpers import (
    LEFT_GROUP,
    RIGHT_GROUP,
    make_config,
    make_prediction,
    make_request,
)


def test_mismatched_player_or_session_is_rejected(
    risk_engine,
    low_risk_request,
) -> None:
    bad_player = low_risk_request.model_copy(
        update={
            "player": low_risk_request.player.model_copy(
                update={"player_id": "other-player"}
            )
        }
    )
    with pytest.raises(RiskInputError):
        risk_engine.assess(bad_player)

    bad_session = low_risk_request.model_copy(
        update={
            "session": low_risk_request.session.model_copy(
                update={"session_id": "other-session"}
            )
        }
    )
    with pytest.raises(RiskInputError):
        risk_engine.assess(bad_session)


def test_mixed_model_lineage_is_rejected(risk_engine, low_risk_request) -> None:
    predictions = list(low_risk_request.predictions)
    changed_metadata = predictions[-1].metadata.model_copy(
        update={"model_id": "other-production-model"}
    )
    predictions[-1] = predictions[-1].model_copy(
        update={"metadata": changed_metadata}
    )
    request = low_risk_request.model_copy(
        update={"predictions": tuple(predictions)}
    )

    with pytest.raises(RiskInputError):
        risk_engine.assess(request)


def test_tampered_prediction_checksum_is_rejected(
    risk_engine,
    low_risk_request,
) -> None:
    predictions = list(low_risk_request.predictions)
    predictions[0] = predictions[0].model_copy(update={"checksum": "0" * 64})
    request = low_risk_request.model_copy(
        update={"predictions": tuple(predictions)}
    )

    with pytest.raises(RiskInputError):
        risk_engine.assess(request)


def test_missing_bilateral_cohort_is_rejected(risk_engine) -> None:
    request = make_request()
    left_only = tuple(
        prediction
        for prediction in request.predictions
        if prediction.metadata.group_id == LEFT_GROUP
    )
    request = request.model_copy(update={"predictions": left_only})

    with pytest.raises(RiskInputError):
        risk_engine.assess(request)


def test_negative_required_prediction_is_rejected(
    risk_engine,
    low_risk_request,
) -> None:
    prediction = low_risk_request.predictions[-1]
    values = list(prediction.predictions)
    values[0] = values[0].model_copy(update={"value": -1.0})
    changed = prediction.model_copy(update={"predictions": tuple(values)})
    request = low_risk_request.model_copy(
        update={"predictions": (*low_risk_request.predictions[:-1], changed)}
    )

    with pytest.raises(RiskInputError):
        risk_engine.assess(request)


def test_missing_required_player_baseline_is_rejected(
    risk_engine,
    low_risk_request,
) -> None:
    baseline = low_risk_request.baseline.model_copy(
        update={"target_values": low_risk_request.baseline.target_values[:-1]}
    )
    request = low_risk_request.model_copy(update={"baseline": baseline})

    with pytest.raises(RiskInputError):
        risk_engine.assess(request)


# --------------------------------------------------------------------- #
# Bilateral cohort identity: source_feature_vector_id, not window bounds #
# --------------------------------------------------------------------- #
#
# Two real Smart Pods each anchor their own Windower to their own first
# frame's wall-clock receive time (see app.etl.aggregation.
# FeatureSetAggregator's docstring) -- a real, expected ~0.3-0.5ms skew
# between the left and right group's window_start/window_end is normal,
# not a synchronization defect. RiskInputValidator's cohort key is
# (source_feature_vector_id, source_timestamp): both fields are copied,
# unmodified, from the single shared RawFeatureVector each side's
# InferenceRequest was built from, so they are identical across groups
# by construction, unlike window bounds. These tests pin that behavior
# down directly against the validator, independent of any particular
# ETL run's timing.


def test_bilateral_windows_with_realistic_ble_skew_form_one_cohort() -> None:
    template = make_request()
    skewed_predictions = (
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=1_000_000.000,
            window_end=1_001_000.000,
            quadriceps=50,
            hamstring=30,
        ),
        make_prediction(
            group_id=RIGHT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=1_000_000.418,  # realistic ~0.4ms BLE-timing skew
            window_end=1_001_000.418,
            quadriceps=50,
            hamstring=30,
        ),
    )
    request = template.model_copy(update={"predictions": skewed_predictions})

    context = RiskInputValidator().validate(request, make_config())

    assert context.history_windows == 1
    assert set(context.latest_by_group) == {LEFT_GROUP, RIGHT_GROUP}


def test_skew_fix_does_not_alter_the_true_per_group_window_bounds() -> None:
    """WorkloadAnalyzer (app/risk_engine/workload.py) still reads the real,
    unmodified per-group window_start/window_end for its own exposure-time
    computation -- the cohort-key change must not round, snap, or otherwise
    fabricate these values away."""
    template = make_request()
    skewed_predictions = (
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=1_000_000.000,
            window_end=1_001_000.000,
            quadriceps=50,
            hamstring=30,
        ),
        make_prediction(
            group_id=RIGHT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=1_000_000.418,
            window_end=1_001_000.418,
            quadriceps=50,
            hamstring=30,
        ),
    )
    request = template.model_copy(update={"predictions": skewed_predictions})

    context = RiskInputValidator().validate(request, make_config())

    left_metadata = context.latest_by_group[LEFT_GROUP].metadata
    right_metadata = context.latest_by_group[RIGHT_GROUP].metadata
    assert left_metadata.window_start == 1_000_000.000
    assert right_metadata.window_start == 1_000_000.418
    assert left_metadata.window_start != right_metadata.window_start


def test_windows_from_different_feature_vectors_remain_separate_cohorts() -> None:
    """Guards against over-merging: dropping window bounds from the cohort
    key must not cause predictions from two DIFFERENT published
    RawFeatureVectors to be folded into one cohort, even when their window
    bounds happen to coincide exactly."""
    cohort_one = (
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-AAA",
            timestamp_offset_seconds=0,
            window_start=0,
            window_end=1000,
            quadriceps=50,
            hamstring=30,
        ),
        make_prediction(
            group_id=RIGHT_GROUP,
            source_id="feature-window-AAA",
            timestamp_offset_seconds=0,
            window_start=0,
            window_end=1000,
            quadriceps=50,
            hamstring=30,
        ),
    )
    cohort_two = (
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-BBB",
            timestamp_offset_seconds=0,
            window_start=0,
            window_end=1000,
            quadriceps=52,
            hamstring=31,
        ),
        make_prediction(
            group_id=RIGHT_GROUP,
            source_id="feature-window-BBB",
            timestamp_offset_seconds=0,
            window_start=0,
            window_end=1000,
            quadriceps=51,
            hamstring=30.5,
        ),
    )
    template = make_request()
    request = template.model_copy(update={"predictions": cohort_one + cohort_two})

    context = RiskInputValidator().validate(request, make_config())

    assert context.history_windows == 2


def test_duplicate_group_predictions_for_one_cohort_are_still_rejected() -> None:
    """A second prediction for the SAME group within the same published
    vector must still be rejected as a duplicate -- even though its window
    bounds differ from the first (e.g. a hypothetical re-inference retry).
    Window bounds are no longer part of what identifies a cohort, so this
    guards against silently treating such a duplicate as two separate,
    each-incomplete cohorts instead of raising."""
    predictions = (
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=0,
            window_end=1000,
            quadriceps=50,
            hamstring=30,
        ),
        make_prediction(
            group_id=LEFT_GROUP,
            source_id="feature-window-001",
            timestamp_offset_seconds=0,
            window_start=5,
            window_end=1005,
            quadriceps=51,
            hamstring=31,
        ),
    )
    template = make_request()
    request = template.model_copy(update={"predictions": predictions})

    with pytest.raises(RiskInputError, match="duplicate predictions for one group"):
        RiskInputValidator().validate(request, make_config())
