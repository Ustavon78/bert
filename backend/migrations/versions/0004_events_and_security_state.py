"""event log and device security state

Revision ID: 0004
Revises: 0003
"""
from typing import Sequence, Union

from alembic import op
import sqlalchemy as sa

# revision identifiers, used by Alembic.
revision: str = "0004"
down_revision: Union[str, None] = "0003"
branch_labels: Union[str, Sequence[str], None] = None
depends_on: Union[str, Sequence[str], None] = None


def upgrade() -> None:
    op.add_column("devices", sa.Column("secure_boot", sa.Boolean(), nullable=True))
    op.add_column("devices", sa.Column("flash_encryption", sa.Boolean(), nullable=True))
    op.add_column("devices", sa.Column("setup_used_at", sa.DateTime(), nullable=True))

    op.create_table(
        "events",
        sa.Column("id", sa.Integer(), autoincrement=True, nullable=False),
        sa.Column("at", sa.DateTime(), nullable=False),
        sa.Column("level", sa.String(length=10), nullable=False),
        sa.Column("kind", sa.String(length=30), nullable=False),
        sa.Column("device_id", sa.String(length=12), nullable=True),
        sa.Column("user", sa.String(length=40), nullable=True),
        sa.Column("message", sa.String(length=500), nullable=False),
        sa.PrimaryKeyConstraint("id"),
    )
    op.create_index(op.f("ix_events_at"), "events", ["at"], unique=False)
    op.create_index(op.f("ix_events_kind"), "events", ["kind"], unique=False)
    op.create_index(op.f("ix_events_device_id"), "events", ["device_id"], unique=False)


def downgrade() -> None:
    op.drop_index(op.f("ix_events_device_id"), table_name="events")
    op.drop_index(op.f("ix_events_kind"), table_name="events")
    op.drop_index(op.f("ix_events_at"), table_name="events")
    op.drop_table("events")
    op.drop_column("devices", "setup_used_at")
    op.drop_column("devices", "flash_encryption")
    op.drop_column("devices", "secure_boot")
