"""devices: onboarding state and enroll code, plus the school WLAN profile

Revision ID: 0006
Revises: 0005
"""
from typing import Sequence, Union

from alembic import op
import sqlalchemy as sa

# revision identifiers, used by Alembic.
revision: str = "0006"
down_revision: Union[str, None] = "0005"
branch_labels: Union[str, Sequence[str], None] = None
depends_on: Union[str, Sequence[str], None] = None


def upgrade() -> None:
    # batch mode: SQLite cannot add a NOT NULL column with a default in place, MySQL can.
    with op.batch_alter_table("devices") as batch:
        batch.add_column(sa.Column("state", sa.String(length=12), nullable=False, server_default="active"))
        batch.add_column(sa.Column("enroll_code", sa.String(length=16), nullable=True))
        batch.add_column(sa.Column("pair_code", sa.String(length=8), nullable=True))
        batch.add_column(sa.Column("enrolled_at", sa.DateTime(), nullable=True))
        batch.create_index("ix_devices_state", ["state"])

    op.create_table(
        "setup_profile",
        sa.Column("id", sa.Integer(), nullable=False),
        sa.Column("ssid", sa.String(length=32), nullable=True),
        sa.Column("password", sa.String(length=63), nullable=True),
        sa.Column("ssid2", sa.String(length=32), nullable=True),
        sa.Column("password2", sa.String(length=63), nullable=True),
        sa.Column("updated_at", sa.DateTime(), nullable=True),
        sa.PrimaryKeyConstraint("id"),
    )


def downgrade() -> None:
    op.drop_table("setup_profile")
    with op.batch_alter_table("devices") as batch:
        batch.drop_index("ix_devices_state")
        batch.drop_column("enrolled_at")
        batch.drop_column("pair_code")
        batch.drop_column("enroll_code")
        batch.drop_column("state")
