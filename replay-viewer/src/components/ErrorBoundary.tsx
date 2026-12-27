import React from 'react';

interface ErrorBoundaryState {
  hasError: boolean;
  message: string;
}

export class ErrorBoundary extends React.Component<
  { children: React.ReactNode },
  ErrorBoundaryState
> {
  constructor(props: { children: React.ReactNode }) {
    super(props);
    this.state = { hasError: false, message: '' };
  }

  static getDerivedStateFromError(error: unknown): ErrorBoundaryState {
    return {
      hasError: true,
      message: error instanceof Error ? error.message : 'An unexpected rendering error occurred.',
    };
  }

  private handleReset = () => {
    this.setState({ hasError: false, message: '' });
  };

  render() {
    if (this.state.hasError) {
      return (
        <div className="empty-state">
          <div className="drop-card">
            <h2>Replay Viewer Error</h2>
            <p>{this.state.message || 'Unable to render this telemetry file.'}</p>
            <div className="drop-actions">
              <button
                type="button"
                className="action-btn primary lg"
                onClick={this.handleReset}
              >
                Reset Viewer
              </button>
            </div>
          </div>
        </div>
      );
    }
    return this.props.children;
  }
}
